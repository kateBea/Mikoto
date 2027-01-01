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

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include <ankerl/unordered_dense.h>

#include <EASTL/algorithm.h>

#include <Assets/Utility.hh>

#include <Core/Profiler.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/File.hh>
#include <Filesystem/FileSystem.hh>
#include <Filesystem/SavedPath.hh>

#include <Project/ExportCheck.hh>
#include <Project/Project.hh>

#include <Scene/World.hh>

#include <Scripting/Behaviour/LuaChecker.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

namespace mikoto::project {

    namespace fs = std::filesystem;

    // A scene larger than this is not one.
    static constexpr core::usize kMostDocumentBytes{ 1024ull * 1024 * 1024 };
    static constexpr core::u32 kDeepestNode{ 256 };

    // The same file missing everywhere is told once.
    using KnownFiles = ankerl::unordered_dense::set<std::string>;

    auto ExportIssue::IsError() const -> bool {
        return mKind <= ExportIssueKind::eUnbuiltScripts;
    }

    auto ExportReport::HasErrors() const -> bool {
        return eastl::any_of( mIssues.begin(), mIssues.end(), []( const ExportIssue &issue ) { return issue.IsError(); } );
    }

    auto GetFirstScene( const Project &project ) -> filesystem::Path {
        const auto &chosen{ project.GetExportSettings().mFirstScene };
        return chosen.IsEmpty() ? project.GetScenePath() : chosen;
    }

    auto GetExportName( const Project &project ) -> eastl::string {
        const auto &name{ project.GetExportSettings().mName };
        return name.empty() ? eastl::string{ project.GetName() } : name;
    }

    auto GetExportFolder( const Project &project ) -> filesystem::Path {
        if ( const auto &chosen{ project.GetExportSettings().mFolder }; !chosen.IsEmpty() ) {
            return chosen;
        }

        const auto folder{ project.GetLocation().GetPathTyped<fs::path>().parent_path() };
        return filesystem::Path{ folder.parent_path() / "Builds" / fs::u8path( MakeProgramName( GetExportName( project ) ).c_str() ) };
    }

    auto GetExportFileName( const Project &project, const ExportSystem system ) -> eastl::string {
        return MakeProgramName( string::Format( "{}-{}-{}", GetExportName( project ), project.GetExportSettings().mVersion, GetExportSystemName( system ) ) );
    }

    // Asks the folders of the open project, which a worker can't.
    static auto FindUnbuiltScripts() -> filesystem::Path {
        using scripting::ProjectScripts;

        const auto project{ ProjectScripts::GetCSharpProject() };
        const bool isUnbuilt{ project.Exists() && !ProjectScripts::GetCSharpAssembly( project ).Exists() };
        return isUnbuilt ? project : filesystem::Path{};
    }

    auto ExportCheckInput::Make( const Project &project ) -> ExportCheckInput {
        return {
            .mProject = project.GetLocation(),
            .mAssets = project.GetAssetsDirectory(),
            .mCache = project.GetCacheDirectory(),
            .mFirstScene = GetFirstScene( project ),
            .mUnbuiltScripts = FindUnbuiltScripts(),
            .mFolder = GetExportFolder( project ),
            .mSettings = project.GetExportSettings(),
        };
    }

    static auto ToUtf8( const fs::path &path ) -> std::string {
        const auto text{ path.generic_u8string() };
        return { reinterpret_cast<const char *>( text.data() ), text.size() };
    }

    static auto IsInside( const fs::path &path, const fs::path &folder ) -> bool {
        const auto relative{ path.lexically_relative( folder ) };
        return !relative.empty() && *relative.begin() != "..";
    }

    // What building the C# scripts leaves beside their project; a game needs only the result, from the cache.
    static auto IsScriptBuild( const fs::path &folder ) -> bool {
        const auto name{ folder.filename() };

        if ( name != "obj" && name != "bin" ) {
            return false;
        }

        std::error_code error{};
        const fs::directory_iterator beside{ folder.parent_path(), error };
        return std::any_of( fs::begin( beside ), fs::end( beside ), []( const auto &entry ) { return entry.path().extension() == ".csproj"; } );
    }

    auto IsLeftBehind( const fs::path &folder, const fs::path &cache ) -> bool {
        const auto name{ folder.filename() };
        return name == ".git" || name == ".idea" || name == ".vs" || filesystem::CacheDirectories::IsReserved( name ) || IsScriptBuild( folder ) ||
               fs::weakly_canonical( folder ) == cache;
    }

    // ---------------------------------------------------------------- What a file is

    enum class DocumentKind : core::u8 {
        eScene,
        eAsset,  // names files as a scene does
        eScript, // text that may name a scene
        eOther,
    };

    static auto GetDocumentKind( const fs::path &file ) -> DocumentKind {
        const auto type{ filesystem::InferFileTypeFromPath( filesystem::Path{ file } ) };
        const auto extension{ file.extension() };

        if ( type == filesystem::FileType::eMikoto_Scene ) {
            return DocumentKind::eScene;
        }

        if ( type == filesystem::FileType::eMikoto_Prefab || extension == ".mktmtl" || extension == ".mktcell" ) {
            return DocumentKind::eAsset;
        }

        for ( const auto *script: { ".lua", ".luau", ".cs", ".cc", ".cpp", ".hh", ".hpp", ".h", ".json", ".yaml", ".rml" } ) {
            if ( extension == script ) {
                return DocumentKind::eScript;
            }
        }

        return DocumentKind::eOther;
    }

    static auto IsScriptSource( const fs::path &file ) -> bool {
        const auto extension{ file.extension() };
        return extension == ".lua" || extension == ".luau" || extension == ".cs" || extension == ".cc" || extension == ".cpp";
    }

    // "Forest" for Forest.mktscn and Forest.mktscn.zst.
    static auto GetSceneName( const fs::path &scene ) -> std::string {
        auto name{ scene.stem() };

        while ( name.has_extension() && ( name.extension() == ".mktscn" || name.extension() == ".zst" ) ) {
            name = name.stem();
        }

        return ToUtf8( name );
    }

    // Whether a text has a name that is not a part of a longer one.
    static auto Mentions( const std::string_view text, const std::string_view name ) -> bool {
        const auto isPart{ []( const char character ) {
            return ( character >= '0' && character <= '9' ) || ( character >= 'A' && character <= 'Z' ) || ( character >= 'a' && character <= 'z' ) || character == '_' || ( character & 0x80 ) != 0;
        } };

        for ( auto place{ text.find( name ) }; place != std::string_view::npos; place = text.find( name, place + 1 ) ) {
            const auto end{ place + name.size() };

            if ( ( place == 0 || !isPart( text[place - 1] ) ) && ( end == text.size() || !isPart( text[end] ) ) ) {
                return true;
            }
        }

        return false;
    }

    // ---------------------------------------------------------------- The check

    class ExportChecker {
    public:
        ExportChecker( const ExportCheckInput &input, const eastl::function<bool()> &isStopped )
            : mInput{ input },
              mIsStopped{ isStopped },
              mFolder{ input.mProject.GetPathTyped<fs::path>().parent_path() },
              mCache{ fs::weakly_canonical( input.mCache.GetPathTyped<fs::path>() ) } {
        }

        auto Run() -> ExportReport {
            MKT_BEGIN_PROFILER();

            CollectFiles();

            for ( const auto &file: mFiles ) {
                if ( mIsStopped && mIsStopped() ) {
                    return eastl::move( mReport );
                }

                ReadFile( file );
            }

            CheckFirstScene();
            CheckUnusedScenes();
            CheckScripts();

            eastl::stable_sort( mReport.mIssues.begin(), mReport.mIssues.end(), []( const ExportIssue &left, const ExportIssue &right ) { return left.mKind < right.mKind; } );
            return eastl::move( mReport );
        }

    private:
        struct Text {
            fs::path mFile{};
            std::string mContents{};
        };

    private:
        auto CollectFiles() -> void {
            const auto games{ mInput.mFolder.GetPathTyped<fs::path>() };
            std::error_code error{};

            for ( auto it{ fs::recursive_directory_iterator{ mFolder, fs::directory_options::skip_permission_denied, error } }; it != fs::recursive_directory_iterator{}; it.increment( error ) ) {
                if ( error ) {
                    break;
                }

                if ( it->is_directory( error ) ) {
                    if ( IsLeftBehind( it->path(), mCache ) || it->path() == games ) {
                        it.disable_recursion_pending();
                    }
                }
                else if ( it->is_regular_file( error ) ) {
                    mFiles.push_back( it->path() );
                }
            }

            std::sort( mFiles.begin(), mFiles.end() );
        }

        auto IsLeftOut( const fs::path &scene ) const -> bool {
            return eastl::find( mInput.mSettings.mLeftOut.begin(), mInput.mSettings.mLeftOut.end(), filesystem::Path{ scene } ) != mInput.mSettings.mLeftOut.end();
        }

        auto AddIssue( const ExportIssueKind kind, const fs::path &file, const fs::path &user = {}, const eastl::string &detail = {} ) -> void {
            mReport.mIssues.push_back( {
                .mKind = kind,
                .mFile = filesystem::Path{ file },
                .mUser = user.empty() ? filesystem::Path{} : filesystem::Path{ user },
                .mDetail = detail,
            } );
        }

        auto ReadFile( const fs::path &file ) -> void {
            const auto kind{ GetDocumentKind( file ) };
            const filesystem::Path path{ file };

            if ( kind == DocumentKind::eScene ) {
                mReport.mScenes.push_back( path );

                if ( IsLeftOut( file ) ) {
                    return;
                }

                ++mReport.mSceneCount;
            }

            mReport.mScriptCount += IsScriptSource( file ) ? 1 : 0;
            mReport.mTextureCount += asset::IsFileImage( path ) ? 1 : 0;
            mReport.mSoundCount += asset::IsFileAudio( path ) ? 1 : 0;

            if ( kind == DocumentKind::eOther ) {
                return;
            }

            if ( kind == DocumentKind::eScript ) {
                std::ifstream stream{ file, std::ios::binary };
                mTexts.push_back( { .mFile = file, .mContents = { std::istreambuf_iterator<char>{ stream }, {} } } );
                return;
            }

            try {
                const auto contents{ filesystem::FileHandle::New( path )->GetDecodedContents( kMostDocumentBytes ) };
                auto document{ core::YamlParser::Parse( contents ) };
                mTexts.push_back( { .mFile = file, .mContents = { contents.data(), contents.size() } } );
                scene::World::ConvertSceneAssetPaths( document, path, false );
                CheckNode( document, file, 0 );
            } catch ( const std::exception &error ) {
                AddIssue( ExportIssueKind::eUnreadableFile, file, {}, error.what() );
            }
        }

        auto CheckNode( const yaml::Node &node, const fs::path &user, const core::u32 depth ) -> void {
            if ( depth > kDeepestNode ) {
                return;
            }

            if ( node.IsSequence() ) {
                for ( const auto &child: node ) {
                    CheckNode( child, user, depth + 1 );
                }
            }
            else if ( node.IsMap() ) {
                for ( const auto &entry: node ) {
                    if ( !scene::World::IsAssetPathKey( entry.first.Scalar().c_str() ) ) {
                        CheckNode( entry.second, user, depth + 1 );
                    }
                    else if ( entry.second.IsScalar() && !entry.second.Scalar().empty() ) {
                        CheckReference( fs::u8path( entry.second.Scalar() ), user );
                    }
                }
            }
        }

        auto CheckReference( const fs::path &named, const fs::path &user ) -> void {
            // Something that isn't a file, such as a shape that the engine makes.
            if ( !named.is_absolute() || !mKnown.insert( ToUtf8( named ) ).second ) {
                return;
            }

            std::error_code error{};

            if ( !fs::exists( named, error ) ) {
                const bool isNeeded{ named.extension() == ".mktmtl" || asset::IsFileModel( filesystem::Path{ named } ) };
                AddIssue( isNeeded ? ExportIssueKind::eNeededFile : ExportIssueKind::eMissingFile, named, user );
                return;
            }

            const auto file{ fs::weakly_canonical( named, error ) };

            if ( !IsInside( file, mFolder ) && !IsInside( file, mCache ) && filesystem::MakeEnginePath( file ).empty() ) {
                AddIssue( ExportIssueKind::eOutsideFile, file, user );
            }
        }

        auto CheckFirstScene() -> void {
            const auto first{ mInput.mFirstScene.GetPathTyped<fs::path>() };
            std::error_code error{};

            if ( first.empty() || !fs::is_regular_file( first, error ) || !IsInside( first, mFolder ) ) {
                AddIssue( ExportIssueKind::eNoFirstScene, first );
            }
        }

        auto CheckUnusedScenes() -> void {
            const auto first{ mInput.mFirstScene.GetPathTyped<fs::path>() };

            for ( const auto &scene: mReport.mScenes ) {
                const auto file{ scene.GetPathTyped<fs::path>() };

                if ( file == first || IsLeftOut( file ) ) {
                    continue;
                }

                const auto name{ GetSceneName( file ) };
                const bool isNamed{ std::any_of( mTexts.begin(), mTexts.end(), [&]( const Text &text ) { return text.mFile != file && Mentions( text.mContents, name ); } ) };

                if ( !isNamed ) {
                    AddIssue( ExportIssueKind::eUnusedScene, file );
                }
            }
        }

        auto CheckScripts() -> void {
            const auto assets{ mInput.mAssets.GetPathTyped<fs::path>() };
            const auto native{ assets / "Scripts" / "Cpp" };

            if ( !mInput.mUnbuiltScripts.IsEmpty() ) {
                AddIssue( ExportIssueKind::eUnbuiltScripts, mInput.mUnbuiltScripts.GetPathTyped<fs::path>() );
            }

            // They may be anywhere among the assets, not only in their own folder.
            const auto isLua{ []( const fs::path &file ) { return file.extension() == ".luau" || file.extension() == ".lua"; } };

            if ( const auto lua{ std::find_if( mFiles.begin(), mFiles.end(), isLua ) }; lua != mFiles.end() ) {
                if ( const auto result{ scripting::CheckLuaScripts( assets ) }; !result.mSucceeded ) {
                    AddIssue( ExportIssueKind::eBrokenScript, assets, {}, result.mOutput );
                }
            }

            const auto isManaged{ []( const fs::path &file ) { return file.extension() == ".cs"; } };

            if ( const auto managed{ std::find_if( mFiles.begin(), mFiles.end(), isManaged ) }; managed != mFiles.end() && mInput.mSettings.IsFor( ExportSystem::eAndroid ) ) {
                AddIssue( ExportIssueKind::eManagedScripts, *managed, {}, GetExportSystemTitle( ExportSystem::eAndroid ) );
            }

            const auto isNative{ [&native]( const fs::path &file ) { return IsInside( file, native ) && IsScriptSource( file ); } };
            const auto source{ std::find_if( mFiles.begin(), mFiles.end(), isNative ) };

            if ( source == mFiles.end() ) {
                return;
            }

            for ( core::u32 system{}; system < kExportSystemCount; ++system ) {
                if ( const auto wanted{ static_cast<ExportSystem>( system ) }; wanted != GetHostSystem() && mInput.mSettings.IsFor( wanted ) ) {
                    AddIssue( ExportIssueKind::eNativeScripts, *source, {}, GetExportSystemTitle( wanted ) );
                }
            }
        }

    private:
        const ExportCheckInput &mInput;
        const eastl::function<bool()> &mIsStopped;
        fs::path mFolder{};
        fs::path mCache{};

        std::vector<fs::path> mFiles{};
        std::vector<Text> mTexts{};
        KnownFiles mKnown{};
        ExportReport mReport{};
    };

    auto CheckExport( const ExportCheckInput &input, const eastl::function<bool()> &isStopped ) -> ExportReport {
        return ExportChecker{ input, isStopped }.Run();
    }
}// namespace mikoto::project
