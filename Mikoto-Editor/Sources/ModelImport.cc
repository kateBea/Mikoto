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
#include <exception>
#include <filesystem>
#include <mutex>
#include <string>
#include <system_error>

#include <EASTL/array.h>

#include <Assets/Utility.hh>

#include <Core/String.hh>

#include <Engine/RuntimeConsole.hh>

#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <Application/BackgroundTasks.hh>
#include <Application/EditorFolders.hh>
#include <Application/EditorPaths.hh>
#include <Application/EditorState.hh>
#include <Application/ModelImport.hh>
#include <Application/ScenePlacement.hh>

namespace mikoto::editor {
    namespace fs = std::filesystem;

    // Where imported models go inside a project's Assets, as MakeAssetProjectLocal puts them.
    static constexpr const char *kModelsFolder{ "Models" };

    // Files that go along with a model: their names contain one of these.
    static constexpr eastl::array<const char *, 3> kNoticeNames{ "license", "copyright", "readme" };

    // The folder that holds all of a model: a prefab's own, or the one the file is in.
    static auto GetModelFolder( const fs::path &model ) -> fs::path {
        const auto &prefabs{ GetEditorPaths().mPrefabs };

        if ( !IsInsideFolder( model, prefabs ) ) {
            return model.parent_path();
        }

        const auto root{ fs::weakly_canonical( prefabs ) };
        return root / *fs::weakly_canonical( model ).lexically_relative( root ).begin();
    }

    static auto FindFile( const fs::path &folder, const fs::path &name ) -> fs::path {
        std::error_code error{};

        for ( fs::recursive_directory_iterator entry{ folder, error }, end; !error && entry != end; entry.increment( error ) ) {
            if ( entry->path().filename() == name ) {
                return entry->path();
            }
        }

        return {};
    }

    static auto IsNotice( const fs::path &file ) -> bool {
        auto name{ file.filename().string() };
        std::ranges::transform( name, name.begin(), []( const unsigned char character ) {
            return static_cast<char>( std::tolower( character ) );
        } );

        return std::ranges::any_of( kNoticeNames, [&]( const char *notice ) {
            return name.find( notice ) != std::string::npos;
        } );
    }

    // The files that say whose work the model is.
    static auto CopyNotices( const fs::path &from, const fs::path &to ) -> void {
        std::error_code error{};

        for ( fs::directory_iterator entry{ from, error }, end; !error && entry != end; entry.increment( error ) ) {
            if ( entry->is_regular_file() && IsNotice( entry->path() ) ) {
                std::error_code copyError{};
                fs::copy_file( entry->path(), to / entry->path().filename(), fs::copy_options::skip_existing, copyError );
            }
        }
    }

    auto CopyModelNotices( const filesystem::Path &model, const filesystem::Path &copy ) -> void {
        const auto from{ model.GetPathTyped<fs::path>() };
        const auto to{ copy.GetPathTyped<fs::path>() };

        // A single file lies among others, where nobody would know what a license belongs to.
        if ( asset::IsFileModel( model ) && from != to && !asset::GetAssetDependencies( copy ).empty() ) {
            CopyNotices( from.parent_path(), to.parent_path() );
        }
    }

    auto IsEditorPrefab( const filesystem::Path &model ) -> bool {
        return IsInsideFolder( model.GetPathTyped<fs::path>(), GetEditorPaths().mPrefabs );
    }

    auto ImportEditorModel( const filesystem::Path &model, const filesystem::Path &assets ) -> filesystem::Path {
        // One at a time, so that two imports of a model share its copy.
        static std::mutex mutex{};
        const std::lock_guard lock{ mutex };

        const auto source{ model.GetPathTyped<fs::path>() };
        const auto folder{ GetModelFolder( source ) };
        const auto name{ folder.filename() };
        const auto copied{ assets.GetPathTyped<fs::path>() / kModelsFolder / name };

        if ( const auto existing{ FindFile( copied, source.filename() ) }; !existing.empty() ) {
            return filesystem::Path{ existing };
        }

        const auto imported{ asset::MakeAssetProjectLocal( model, assets, asset::AssetType::eModel, filesystem::Path{ name }.GetPath() ) };
        const auto target{ imported.GetPathTyped<fs::path>().parent_path() };
        CopyNotices( folder, target );
        CopyNotices( source.parent_path(), target );
        return imported;
    }

    PrefabPlacer::PrefabPlacer( EditorState &state, BackgroundTasks &tasks, ScenePlacer &placer )
        : mState{ state }, mTasks{ tasks }, mPlacer{ placer } {
    }

    auto PrefabPlacer::Place( const filesystem::Path &model, const core::double3 &place ) -> void {
        const eastl::string key{ model.GetPath() };
        mWaiting[key].push_back( { .mScene = mState.mActiveScene, .mPlace = place } );

        // Refused while the same prefab is being copied; that task places this one too.
        ( void )mTasks.Start( key, MKT_LOC( "prefab_import_title" ),
            [this, key, model, assets = mState.mCommands.mGetProjectAssets()]( BackgroundTaskProgress &progress ) -> BackgroundTasks::Finisher {
                progress.Begin( model.GetDirectory().GetFilename() );

                try {
                    const auto imported{ ImportEditorModel( model, assets ) };
                    return [this, key, imported]() {
                        Finish( key, imported );
                    };
                } catch ( const std::exception &error ) {
                    return [this, key, message = eastl::string{ error.what() }]() {
                        mWaiting.erase( key );
                        engine::RuntimeConsole::Get()->Error( string::Format( "{}: {}", MKT_LOC( "prefab_import_failed" ).c_str(), message.c_str() ) );
                    };
                }
            } );
    }

    auto PrefabPlacer::Finish( const eastl::string &key, const filesystem::Path &imported ) -> void {
        const auto destinations{ eastl::move( mWaiting[key] ) };
        mWaiting.erase( key );

        for ( const auto &[scene, place]: destinations ) {
            // Another scene was opened, or the game started, while the files were copied.
            if ( scene == mState.mActiveScene && !mState.mRuntimeActive ) {
                mPlacer.Place( { &imported, 1 }, place );
            }
        }
    }
}// namespace mikoto::editor
