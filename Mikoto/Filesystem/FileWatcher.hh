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

#ifndef MIKOTO_FILESYSTEM_FILE_WATCHER_HH
#define MIKOTO_FILESYSTEM_FILE_WATCHER_HH

#include <mutex>

#include <EASTL/chrono.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/functional.h>
#include <EASTL/unique_ptr.h>

#include <Platform/Windows/Windows.hh>

#include <FileWatch.hh>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FileSystem/Path.hh>

namespace mikoto::filesystem {

    /** What happened to a file. */
    enum class FileWatchEvent {
        eInvalid,
        eModified,
        eCreated,
        eDeleted,
        eMoved
    };

    using WatcherCallback = eastl::function<void( const Path& path, FileWatchEvent )>;

    /**
     * Watches one folder and tells each registered file of its own changes.
     *
     * An OS watch costs two threads and a handle, so the files of a folder share one
     * ( on Windows it also covers the folders below ) instead of each spending its own.
     */
    class FileWatcher final {
    public:
        /**
         * eventTimeOut is used for debouncing (in ms).
         * Helps to prevent redundant, rapid-fire actions by waiting for an event to
         * stop triggering (e.g., after 100-500ms) before executing a handler
         */
        explicit FileWatcher( const Path& directory, core::u32 timeOut = 500 );

        /**
         * Calls back on changes to target, a file or folder inside the watched folder.
         * @param target Absolute path; the watched folder itself hears every change inside it.
         */
        auto RegisterWatchCallback( const Path& target, WatcherCallback&& callback ) -> void;

    private:
        Path mWatchedPath{};
        eastl::chrono::milliseconds mDebounceTime{};

        // Callbacks by their target's path inside the folder, '/'-separated; "" is the folder itself.
        ankerl::unordered_dense::map<eastl::string, eastl::vector<WatcherCallback>> mCallbacks{};
        std::mutex mCallbacksMutex{};

        // filewatch::FileWatch has specialization for std::string
        eastl::unique_ptr<filewatch::FileWatch<std::string>> mWatcher{};
    };
}// namespace mikoto::filesystem

#endif// MIKOTO_FILESYSTEM_FILE_WATCHER_HH
