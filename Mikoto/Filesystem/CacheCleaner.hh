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

#ifndef MIKOTO_FILESYSTEM_CACHE_CLEANER_HH
#define MIKOTO_FILESYSTEM_CACHE_CLEANER_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/Path.hh>

namespace mikoto::filesystem {

    /** How many files a cache holds, and how large they are together. */
    struct CacheUsage {
        core::usize mFiles{};
        core::u64 mBytes{};
    };

    /**
     * Keeps the caches small. Everything here walks folders, so it belongs on a worker; files that
     * can't be read or deleted are skipped.
     */
    class CacheCleaner final {
    public:
        CacheCleaner() = delete;

        /** Deletes everything inside a cache folder. */
        static auto Clear( const Path &folder ) -> CacheUsage;

        /**
         * Deletes what a project's cache holds for source files that are gone.
         *
         * @param roots The project, copied by the caller: another one may open meanwhile.
         * @return What was deleted.
         */
        static auto RemoveStale( const CacheRoots &roots ) -> CacheUsage;

        /**
         * Brings a cache under a limit by deleting its least recently used textures, models,
         * thumbnails and shaders. Images extracted from models stay: materials name them.
         *
         * @param cache A project's cache, or the user's.
         * @param limitBytes Zero for no limit.
         * @param isOpenProject Models with clusters stay there and don't count: they would have to be made again at once.
         *                      Elsewhere that holds for those used within the last month.
         * @return What was deleted.
         */
        static auto Trim( const Path &cache, core::u64 limitBytes, bool isOpenProject ) -> CacheUsage;

        /** RemoveStale and Trim for a project, then Trim for what the user's projects share. */
        static auto Run( const CacheRoots &roots, core::u64 limitBytes ) -> void;

        MKT_NODISCARD static auto Measure( const Path &folder ) -> CacheUsage;
    };
}// namespace mikoto::filesystem

#endif// MIKOTO_FILESYSTEM_CACHE_CLEANER_HH
