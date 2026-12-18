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

#include <chrono>
#include <filesystem>

#include <EASTL/utility.h>
#include <EASTL/unique_ptr.h>

#include <Platform/Windows/Windows.hh>

#include <FileWatch.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Filesystem/FileSystem.hh>
#include <Filesystem/FileWatcher.hh>
#include <Filesystem/FileWatcherService.hh>

namespace mikoto::filesystem {

    using namespace mikoto::core;

    // Windows watches a folder's subfolders too ( ReadDirectoryChangesW with a subtree ), so one
    // watch serves a whole tree; inotify watches a single folder.
#if defined( MIKOTO_PLATFORM_WINDOWS )
    static constexpr bool kWatchesSubfolders{ true };
#else
    static constexpr bool kWatchesSubfolders{ false };
#endif

    FileWatcherService::FileWatcherService( const FileWatcherServiceCreateInfo& ) {
    }

    auto FileWatcherService::Watch( const Path& path, WatcherCallback&& callback ) -> void {
        MKT_BEGIN_PROFILER();
        std::lock_guard lock{ mWatcherInsertMutex };

        if ( !mAcceptingWatches ) {
            return;
        }

        const auto target{ path.ToAbsolute().GetPathTyped<std::filesystem::path>().lexically_normal() };
        std::error_code error{};
        const auto folder{ std::filesystem::is_directory( target, error ) ? target : target.parent_path() };
        auto* watcher{ FindWatcher( folder ) };

        if ( !watcher ) {
            watcher = mWatchedPaths.try_emplace( Path{ folder }, eastl::make_unique<FileWatcher>( Path{ folder } ) ).first->second.get();
        }

        watcher->RegisterWatchCallback( Path{ target }, eastl::move( callback ) );
    }

    auto FileWatcherService::FindWatcher( const std::filesystem::path& folder ) -> FileWatcher* {
        for ( auto current{ folder };; current = current.parent_path() ) {
            if ( const auto found{ mWatchedPaths.find( Path{ current } ) }; found != mWatchedPaths.end() ) {
                return found->second.get();
            }

            if ( !kWatchesSubfolders || current == current.parent_path() ) {
                return nullptr;
            }
        }
    }

    auto FileWatcherService::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        MKT_CORE_LOGGER_INFO( "Initializing FileWatcherService..." );

        std::lock_guard lock{ mWatcherInsertMutex };

        mAcceptingWatches = true;
        mIsInitialized = true;
    }

    auto FileWatcherService::Shutdown() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Shutting down FileWatcherService..." );

        decltype( mWatchedPaths ) retired{};
        {
            std::lock_guard lock{ mWatcherInsertMutex };
            mAcceptingWatches = false;

            // ankerl's member swap uses ADL, which finds both std::swap and
            // eastl::swap for this map. Move ownership without that lookup.
            retired = eastl::move( mWatchedPaths );
        }

        // Destruction joins watcher threads. Do it outside the registration
        // mutex so a finishing callback can attempt Watch() and return safely.
        retired.clear();

        mIsInitialized = false;
    }
}// namespace mikoto::filesystem
