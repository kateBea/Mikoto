//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.


#include <filesystem>
#include <string>
#include <string_view>

#include <ankerl/unordered_dense.h>

#include <Core/Profiler.hh>

#include <Filesystem/SavedPath.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scene/WorldPreview.hh>
#include <Scene/WorldTextWriter.hh>

namespace mikoto::scene {

    using namespace mikoto::core;

    // Marks that a scene names its files from its own folder.
    static constexpr const char *kRelativePathsKey{ "RelativeAssetPaths" };

    // Rewrites the paths in a text that a YAML emitter wrote. Reading the whole text as YAML again would take longer than
    // writing it did, and an emitter puts every key of a block on a line of its own.
    class PathRewriter final {
    public:
        explicit PathRewriter( const filesystem::Path &sceneFile )
            : mSceneFile{ sceneFile }, mFolder{ std::filesystem::absolute( sceneFile.GetPathTyped<std::filesystem::path>() ).parent_path() } {
        }

        auto Rewrite( const std::string_view text ) -> eastl::string {
            eastl::string result{};
            result.reserve( text.size() );

            for ( usize begin{}; begin < text.size(); ) {
                const auto end{ glm::min( text.find( '\n', begin ), text.size() ) };
                RewriteLine( text.substr( begin, end - begin ), result );

                if ( end < text.size() ) {
                    result.push_back( '\n' );
                }

                begin = end + 1;
            }

            return result;
        }

    private:
        // [Internal usage]
        auto RewriteLine( const std::string_view line, eastl::string &result ) -> void {
            // Past the indentation and the dashes of lists.
            const auto start{ glm::min( line.find_first_not_of( " -" ), line.size() ) };
            const auto content{ line.substr( start ) };
            const auto colon{ content.find( ": " ) };
            const bool hasKey{ colon != std::string_view::npos && content.find_first_of( "\"'{[" ) > colon };
            const auto value{ hasKey ? content.substr( colon + 2 ) : content };

            const auto isPath{ hasKey && World::IsAssetPathKey( eastl::string_view{ content.data(), colon } ) };
            const auto hasMaps{ ( value.starts_with( '{' ) || value.starts_with( '[' ) ) && value.find( '{' ) != std::string_view::npos };

            if ( !isPath && !hasMaps ) {
                result.append( line.data(), line.size() );
                return;
            }

            const auto &saved{ isPath ? RewritePath( value ) : RewriteMaps( value ) };
            result.append( line.data(), line.size() - value.size() );
            result.append( saved.data(), saved.size() );
        }

        // A large world names the same few files again and again.
        auto RewritePath( const std::string_view value ) -> const std::string & {
            const auto [entry, isNew]{ mSaved.try_emplace( std::string{ value } ) };

            if ( isNew ) {
                const auto path{ core::YamlParser::Parse( entry->first ).as<std::string>( "" ) };
                const bool isFile{ !path.empty() && !path.starts_with( ActorMaterialFiles::kRetainedPrefix ) };
                entry->second = isFile ? core::YamlParser::Write( yaml::Node{ filesystem::MakeSavedPath( std::filesystem::u8path( path ), mFolder ) } ) : entry->first;
            }

            return entry->second;
        }

        // Maps that are written within one line.
        auto RewriteMaps( const std::string_view value ) -> const std::string & {
            const auto node{ core::YamlParser::Parse( std::string{ value } ) };
            World::ConvertSceneAssetPaths( node, mSceneFile, true );
            mMaps = core::YamlParser::Write( node );
            return mMaps;
        }

    private:
        filesystem::Path mSceneFile{};
        std::filesystem::path mFolder{};
        ankerl::unordered_dense::map<std::string, std::string> mSaved{};
        std::string mMaps{};
    };

    WorldTextWriter::WorldTextWriter( const World &world, const filesystem::Path &filename, const bool copyMaterials )
        : mWorld{ world }, mFilename{ filename }, mMaterialFiles{ filename, copyMaterials } {
        const WorldPreviewPause pause{ mWorld };
        mEmitter << yaml::kBeginMap;
        mWorld.SerializeSettings( mEmitter );
        mEmitter << yaml::kKey << "Objects" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto *root: mWorld.GetRootActors() ) {
            if ( !root->HasComponent<TemporaryComponent>() ) {
                mRoots.push_back( root->GetComponent<TagComponent>().GetGuid() );
            }
        }
    }

    auto WorldTextWriter::Write( const std::chrono::milliseconds time ) -> bool {
        MKT_BEGIN_PROFILER();
        const WorldPreviewPause pause{ mWorld };
        const auto start{ std::chrono::steady_clock::now() };

        while ( !mIsFinished && std::chrono::steady_clock::now() - start < time ) {
            WriteNextRecord();
        }

        return mIsFinished;
    }

    auto WorldTextWriter::GetText() const -> eastl::string {
        MKT_BEGIN_PROFILER();
        return PathRewriter{ mFilename }.Rewrite( std::string_view{ mEmitter.c_str(), mEmitter.size() } );
    }

    // Opens the record of the next actor, or closes one whose children are written.
    auto WorldTextWriter::WriteNextRecord() -> void {
        if ( mOpen.empty() ) {
            if ( mNextRoot < mRoots.size() ) {
                OpenRecord( mRoots[mNextRoot++] );
            }
            else {
                Finish();
            }

            return;
        }

        auto &open{ mOpen.back() };
        const auto *actor{ mWorld.FindByID( open.mID ) };
        const auto *children{ actor ? MKT_ADDRESSOF( actor->GetComponent<RelationComponent>().GetChildren() ) : nullptr };

        if ( children && open.mNextChild < children->size() ) {
            OpenRecord( *( children->begin() + open.mNextChild++ ) );
        }
        else {
            CloseActorRecord( mEmitter );
            mOpen.pop_back();
        }
    }

    auto WorldTextWriter::OpenRecord( const u64 id ) -> void {
        if ( const auto *actor{ mWorld.FindByID( id ) } ) {
            ComponentWriter writer{ .mWorld = mWorld, .mActor = *actor, .mOutput = mEmitter, .mMaterialFiles = mMaterialFiles, .mMaterials = mMaterials };
            OpenActorRecord( writer );
            mOpen.push_back( { .mID = id } );
        }
    }

    auto WorldTextWriter::Finish() -> void {
        mEmitter << yaml::kEndSequence;
        mEmitter << yaml::kKey << "Materials" << yaml::kValue << mMaterials.mReferences;
        mEmitter << yaml::kKey << kRelativePathsKey << yaml::kValue << true;
        mEmitter << yaml::kEndMap;
        mIsFinished = true;
    }
}// namespace mikoto::scene
