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

#ifndef MIKOTO_FILESYSTEM_CACHE_DIRECTORIES_HH
#define MIKOTO_FILESYSTEM_CACHE_DIRECTORIES_HH

#include <filesystem>

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::filesystem {

    /** What a cached file is; each kind has its own folder. */
    enum class CacheKind : core::u8 {
        eTextures,
        eModels,
        eAnimations,
        eEmbedded,
        eMetadata,
        eThumbnails,
        eScripts,
    };

    /** The open project's folders; all empty while no project is open. */
    struct CacheRoots {
        Path mProject{}; /**< the project file's folder */
        Path mCache{}; /**< what the project can rebuild */
        Path mWork{}; /**< what it can't: undo's trash, Play's files */
        bool mIsSealed{}; /**< the cache came with a packaged game ( CacheDirectories::kSealFile ) */
    };

    /**
     * Where everything the engine generates goes. Nothing else builds a cache path.
     *
     * @code{.unparsed}
     *   Per user, shared by every project and build ( GetUserRoot ):
     *     Shaders/<api>/  Pipelines/  Previews/     the engine's own
     *     Shared/<kind>/                            files outside the open project, built-in ones included
     *     Projects/<name>/                          projects that ship with the application
     *
     *   Per project, beside its Assets:
     *     .cache/<kind>/    can always be rebuilt
     *     .mikoto/          can not: Trash/, and Play/ while playing
     * @endcode
     *
     * A cached file is named after its source, "Brick_Albedo.5b2c91aa.ktx2". The digits hash the
     * source's key: its path from the folder it belongs to, so moving a project keeps its cache.
     *
     * Safe to call from any thread.
     */
    class CacheDirectories final {
    public:
        static constexpr eastl::string_view kCacheFolder{ ".cache" };
        static constexpr eastl::string_view kWorkFolder{ ".mikoto" };

        // Inside the work folder.
        static constexpr eastl::string_view kTrashFolder{ "Trash" };
        static constexpr eastl::string_view kPlayFolder{ "Play" };

        /**
         * In the cache of a packaged game: what is there was made for exactly the files beside it. Their dates
         * don't say so any more, since copying and unpacking a game changes them.
         */
        static constexpr eastl::string_view kSealFile{ "sealed" };

        /** The clusters of a model, beside its cook. They can take many gigabytes, and hours to make again. */
        static constexpr eastl::string_view kClustersExtension{ ".mkpages" };

        // Inside the user's cache.
        static constexpr eastl::string_view kShadersFolder{ "Shaders" };
        static constexpr eastl::string_view kPipelinesFolder{ "Pipelines" };
        static constexpr eastl::string_view kSharedFolder{ "Shared" };
        static constexpr eastl::string_view kPreviewsFolder{ "Previews" };
        static constexpr eastl::string_view kProjectsFolder{ "Projects" };
        static constexpr eastl::string_view kImagesFolder{ "Images" }; /**< what debug passes save */

        CacheDirectories() = delete;

        /** Files inside @p project are cached in @p cache from now on. */
        static auto SetProject( const Path &project, const Path &cache ) -> void;
        static auto ClearProject() -> void;

        /** Projects in this folder ship with the application, as those in its Resources do: their
         * caches go to the user's cache ( GetProjectCache ). */
        static auto SetBundledFolder( const Path &folder ) -> void;

        /** Marks a cached file as used now, so the cleanup keeps it longer than unused ones. */
        static auto Touch( const Path &path ) -> void;

        MKT_NODISCARD static auto GetRoots() -> CacheRoots;
        MKT_NODISCARD static auto GetWorkDirectory() -> Path;

        /**
         * The per-user cache: %LOCALAPPDATA%/Mikoto/Cache on Windows, ~/Library/Caches/Mikoto on
         * macOS, $XDG_CACHE_HOME/Mikoto ( ~/.cache by default ) elsewhere, and the temporary
         * folder when none of them is set.
         * https://specifications.freedesktop.org/basedir-spec/latest/
         */
        MKT_NODISCARD static auto GetUserRoot() -> Path;
        MKT_NODISCARD static auto GetUserDirectory( eastl::string_view folder ) -> Path;

        /** Where the pipelines one graphics API compiled for one graphics card are kept. */
        MKT_NODISCARD static auto GetPipelinesFile( eastl::string_view api, eastl::string_view card ) -> Path;

        /** The cache of the project whose file this is: beside its Assets, or in the user's cache
         * for a project that ships with the application, whose folder may be read-only. A packaged
         * game keeps the cache it came with ( kSealFile ). */
        MKT_NODISCARD static auto GetProjectCache( const Path &projectFile ) -> Path;

        MKT_NODISCARD static auto GetKindName( CacheKind kind ) -> eastl::string_view;

        /**
         * A path that means the same after a project moves or in another build: "project:/Assets/a.png",
         * "cache:/...", "user:/..." ( the user's cache ) or "app:/Resources/a.png". A file in none
         * of those folders keeps its absolute path.
         */
        MKT_NODISCARD static auto GetKey( const Path &path ) -> eastl::string;
        MKT_NODISCARD static auto GetKey( const Path &path, const CacheRoots &roots ) -> eastl::string;

        /** The file a key stands for; text that is no key is taken as a path. */
        MKT_NODISCARD static auto Resolve( eastl::string_view key ) -> Path;

        /** Whether the key names a file inside a cache, which a cleared cache no longer has. */
        MKT_NODISCARD static auto IsCacheKey( eastl::string_view key ) -> bool;

        /** Eight hexadecimal digits for a key. Letter case doesn't matter, as in Windows paths. */
        MKT_NODISCARD static auto HashKey( eastl::string_view key ) -> eastl::string;

        /** "<name>.<hash of the key>", the name cut short when it is long. */
        MKT_NODISCARD static auto GetEntryName( eastl::string_view name, eastl::string_view key ) -> eastl::string;

        /**
         * Where what is made from a source is cached.
         *
         * @param kind What is made from it.
         * @param source The source file.
         * @param extension With its dot; empty for a folder.
         * @param folder A folder inside the kind's own, or empty.
         * @return The path. Nothing is created.
         */
        MKT_NODISCARD static auto GetEntry( CacheKind kind, const Path &source, eastl::string_view extension, eastl::string_view folder = {} ) -> Path;

        /** Whether a folder of this name holds the engine's files, which no browser or scan lists. */
        MKT_NODISCARD static auto IsReserved( const std::filesystem::path &name ) -> bool;
    };
}// namespace mikoto::filesystem

#endif// MIKOTO_FILESYSTEM_CACHE_DIRECTORIES_HH
