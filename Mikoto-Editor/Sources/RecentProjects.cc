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
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <SDL3/SDL_time.h>

#include <EASTL/hash_set.h>

#include <Application/EditorFolders.hh>
#include <Application/RecentProjects.hh>
#include <Application/SceneViewer.hh>
#include <Core/String.hh>
#include <Core/YamlParser.hh>
#include <Filesystem/CacheDirectories.hh>

namespace mikoto::editor {

    static constexpr core::i32 kListVersion{ 1 };
    static constexpr const char *kPreviewExtension{ ".png" };
    static constexpr const char *kListFile{ "Recent projects.yaml" };

    // The preview "Save project preview" writes beside a project, which the home screen's demos have too.
    static constexpr const char *kProjectPreviewExtension{ ".preview.png" };

    // 64-bit FNV-1a: stable across runs and compilers, unlike std::hash, so a preview keeps its name.
    // http://www.isthe.com/chongo/tech/comp/fnv/index.html
    static constexpr core::u64 kFnvOffsetBasis{ 14695981039346656037ull };
    static constexpr core::u64 kFnvPrime{ 1099511628211ull };

    // The path that identifies a project: absolute, normalized, with forward slashes; Windows
    // paths ignore case, so they are compared in lower case there.
    static auto GetProjectKey( const filesystem::Path &projectFile ) -> std::string {
        std::error_code error{};
        auto key{ std::filesystem::weakly_canonical( projectFile.GetPathTyped<std::filesystem::path>(), error ).lexically_normal().generic_string() };

#if defined( _WIN32 )
        std::ranges::transform( key, key.begin(), []( unsigned char character ) { return static_cast<char>( std::tolower( character ) ); } );
#endif

        return key;
    }

    static auto HashProjectKey( const std::string &key ) -> core::u64 {
        core::u64 hash{ kFnvOffsetBasis };

        for ( const auto character: key ) {
            hash = ( hash ^ static_cast<core::u8>( character ) ) * kFnvPrime;
        }

        return hash;
    }

    static auto GetPreviewFolder() -> std::filesystem::path {
        return filesystem::CacheDirectories::GetUserDirectory( filesystem::CacheDirectories::kPreviewsFolder ).GetPathTyped<std::filesystem::path>();
    }

    static auto GetPreviewName( const std::string &key ) -> std::string {
        return string::Format( "{:016x}{}", HashProjectKey( key ), kPreviewExtension ).c_str();
    }

    static auto Now() -> core::i64 {
        SDL_Time now{};
        return SDL_GetCurrentTime( &now ) ? static_cast<core::i64>( now ) : 0;
    }

    auto RecentProjects::Load() -> RecentProjects {
        RecentProjects list{};
        const auto path{ GetEditorPreferencePath( kListFile ) };
        std::error_code error{};

        if ( path.empty() || !std::filesystem::is_regular_file( path, error ) ) {
            return list;
        }

        try {
            const auto document{ core::YamlParser::ParseFile( path.string() ) };

            if ( document["Version"].as<core::i32>( 0 ) != kListVersion || !document["Projects"].IsSequence() ) {
                return list;
            }

            for ( const auto &entry: document["Projects"] ) {
                RecentProject project{
                    .mPath = filesystem::Path{ entry["Path"].as<std::string>( "" ).c_str() },
                    .mName = entry["Name"].as<std::string>( "" ).c_str(),
                    .mOpenedAt = entry["OpenedAt"].as<core::i64>( 0 ),
                    .mSavedAt = entry["SavedAt"].as<core::i64>( 0 ),
                };

                if ( !project.mPath.IsEmpty() && list.mProjects.size() < kMaxProjects ) {
                    list.mProjects.push_back( eastl::move( project ) );
                }
            }
        } catch ( const yaml::Exception & ) {
            // A damaged file only loses the list.
            return RecentProjects{};
        }

        return list;
    }

    auto RecentProjects::IsListable( const filesystem::Path &projectFile ) -> bool {
        return !projectFile.IsEmpty() && !IsDemoProject( projectFile ) && !IsSceneViewerProject( projectFile );
    }

    auto RecentProjects::GetPreviewPath( const filesystem::Path &projectFile ) -> filesystem::Path {
        return filesystem::Path{ GetPreviewFolder() / GetPreviewName( GetProjectKey( projectFile ) ) };
    }

    auto RecentProjects::FindPreview( const filesystem::Path &projectFile ) -> filesystem::Path {
        std::error_code error{};

        if ( auto cached{ GetPreviewPath( projectFile ) }; std::filesystem::is_regular_file( cached.GetPathTyped<std::filesystem::path>(), error ) ) {
            return cached;
        }

        auto beside{ projectFile.GetPathTyped<std::filesystem::path>() };
        beside.replace_extension( kProjectPreviewExtension );
        return std::filesystem::is_regular_file( beside, error ) ? filesystem::Path{ beside } : filesystem::Path{};
    }

    auto RecentProjects::Touch( const filesystem::Path &projectFile, eastl::string_view name ) -> RecentProject * {
        if ( !IsListable( projectFile ) ) {
            return nullptr;
        }

        const auto key{ GetProjectKey( projectFile ) };
        RecentProject entry{ .mPath = projectFile.ToAbsolute() };

        if ( const auto found{ eastl::find_if( mProjects.begin(), mProjects.end(), [&key]( const RecentProject &project ) {
                 return GetProjectKey( project.mPath ) == key;
             } ) };
             found != mProjects.end() ) {
            entry = eastl::move( *found );
            mProjects.erase( found );
        }

        entry.mName = name;
        mProjects.insert( mProjects.begin(), eastl::move( entry ) );

        if ( mProjects.size() > kMaxProjects ) {
            mProjects.resize( kMaxProjects );
        }

        return &mProjects.front();
    }

    auto RecentProjects::MarkOpened( const filesystem::Path &projectFile, eastl::string_view name ) -> void {
        if ( auto *project{ Touch( projectFile, name ) } ) {
            project->mOpenedAt = Now();
            Save();
            PrunePreviews();
        }
    }

    auto RecentProjects::MarkSaved( const filesystem::Path &projectFile, eastl::string_view name ) -> void {
        if ( auto *project{ Touch( projectFile, name ) } ) {
            project->mSavedAt = Now();
            Save();
        }
    }

    auto RecentProjects::Remove( const filesystem::Path &projectFile ) -> void {
        const auto key{ GetProjectKey( projectFile ) };
        const auto erased{ eastl::erase_if( mProjects, [&key]( const RecentProject &project ) {
            return GetProjectKey( project.mPath ) == key;
        } ) };

        if ( erased > 0 ) {
            Save();
            PrunePreviews();
        }
    }

    auto RecentProjects::GetProjects() const -> eastl::span<const RecentProject> {
        return { mProjects.data(), mProjects.size() };
    }

    auto RecentProjects::Save() const -> void {
        const auto path{ GetEditorPreferencePath( kListFile ) };

        if ( path.empty() ) {
            return;
        }

        yaml::Emitter out{};
        out << yaml::kBeginMap;
        out << yaml::kKey << "Version" << yaml::kValue << kListVersion;
        out << yaml::kKey << "Projects" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &project: mProjects ) {
            out << yaml::kBeginMap;
            out << yaml::kKey << "Path" << yaml::kValue << project.mPath.GetC_Str();
            out << yaml::kKey << "Name" << yaml::kValue << project.mName.c_str();
            out << yaml::kKey << "OpenedAt" << yaml::kValue << project.mOpenedAt;
            out << yaml::kKey << "SavedAt" << yaml::kValue << project.mSavedAt;
            out << yaml::kEndMap;
        }

        out << yaml::kEndSequence;
        out << yaml::kEndMap;

        std::ofstream stream{ path, std::ios::binary | std::ios::trunc };
        stream << out.c_str();
    }

    auto RecentProjects::PrunePreviews() const -> void {
        const auto folder{ GetPreviewFolder() };
        std::error_code error{};

        if ( !std::filesystem::is_directory( folder, error ) ) {
            return;
        }

        eastl::hash_set<eastl::string> kept{};

        for ( const auto &project: mProjects ) {
            kept.insert( GetPreviewName( GetProjectKey( project.mPath ) ).c_str() );
        }

        for ( const auto &entry: std::filesystem::directory_iterator{ folder, error } ) {
            if ( entry.path().extension() == kPreviewExtension && kept.find( entry.path().filename().string().c_str() ) == kept.end() ) {
                std::error_code removal{};
                std::filesystem::remove( entry.path(), removal );
            }
        }
    }
}// namespace mikoto::editor
