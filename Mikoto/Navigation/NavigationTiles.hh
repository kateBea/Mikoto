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

#ifndef MIKOTO_NAVIGATION_NAVIGATION_TILES_HH
#define MIKOTO_NAVIGATION_NAVIGATION_TILES_HH

#include <atomic>
#include <mutex>

#include <ankerl/unordered_dense.h>

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Navigation/NavigationLevel.hh>

namespace mikoto::navigation {

    /** Which tile, counted from the origin of the level. */
    struct NavigationTileKey {
        core::i32 mX{};
        core::i32 mZ{};

        MKT_NODISCARD auto operator==( const NavigationTileKey & ) const -> bool = default;
    };

    struct NavigationTileKeyHash {
        using is_avalanching = void;

        MKT_NODISCARD auto operator()( const NavigationTileKey &key ) const noexcept -> core::u64;
    };

    /** A square of the surface, as Detour keeps it. No data: nobody walks there. */
    struct NavigationTile {
        NavigationTileKey mKey{};
        core::u64 mHash{}; /**< of what it was made from */
        eastl::vector<core::ubyte> mData{};
        bool mIsGone{};    /**< nothing is there any more, not even something in the way */
    };

    using NavigationTileHashes = ankerl::unordered_dense::map<NavigationTileKey, core::u64, NavigationTileKeyHash>;

    /** What a surface is made with. Another one makes all of it again. */
    struct NavigationPlan {
        NavigationSettings mSettings{};
        bool mIsFlat{}; /**< a 2D world */

        /** Only what is in here; none for everything there is. */
        eastl::optional<NavigationBounds> mBox{};

        core::double3 mOrigin{}; /**< of the level, in the world */

        MKT_NODISCARD auto operator==( const NavigationPlan & ) const -> bool = default;
    };

    /** A surface on disk. */
    struct NavigationFile {
        NavigationPlan mPlan{};
        core::u32 mTileCells{};
        eastl::vector<NavigationTile> mTiles{};
    };

    /** @return Nothing for a file that is missing, damaged or of another version. */
    MKT_NODISCARD auto ReadNavigationFile( const filesystem::Path &path ) -> eastl::optional<NavigationFile>;

    /** Writes beside the file first, so that a full disk leaves the old one. @return False if it could not. */
    auto WriteNavigationFile( const filesystem::Path &path, const NavigationFile &file ) -> bool;

    /** Cells along a tile. */
    inline constexpr core::u32 kNavigationTileCells{ 64 };
    inline constexpr core::u32 kMostNavigationTileCells{ 256 };

    /** The most tiles of a surface, and polygons of a tile: together they fill the 22 bits that Detour has for them. */
    inline constexpr core::u32 kMostNavigationTiles{ 1u << 14 };
    inline constexpr core::u32 kMostNavigationPolygons{ 1u << 8 };

    /** A shape and, for a mesh, those of its triangles that are near a tile; none for all of them. */
    struct NavigationTileShape {
        const NavigationShape *mShape{};
        eastl::optional<eastl::span<const core::u32>> mTriangles{};
    };

    /** A tile of the surface over the shapes around it. Made by Recast. */
    MKT_NODISCARD auto BuildNavigationTile( const NavigationPlan &plan, core::u32 tileCells, const NavigationTileKey &key, eastl::span<const NavigationTileShape> shapes ) -> eastl::vector<core::ubyte>;

    /**
     * Brings the tiles of a surface up to date with its level on the worker threads. The main thread takes what is done.
     * What a tile is made from is hashed, and only the tiles that come out different are made.
     */
    class NavigationBuild final {
    public:
        struct CreateInfo {
            NavigationPlan mPlan{};

            /** Of the tiles that are there; others are taken if the level needs larger ones, and then all tiles are new. */
            core::u32 mTileCells{ kNavigationTileCells };
            eastl::vector<NavigationShapeHandle> mShapes{};

            /** What the surface has now. */
            NavigationTileHashes mHashes{};

            /** Looked at first: its tiles are taken where they fit. */
            filesystem::Path mFile{};

            /**
             * The shapes are not all of the level ( world partition ). Then only tiles that one of these touches are made,
             * and the others stay as they are, or as the file says.
             */
            bool mIsPartial{};
            eastl::vector<NavigationBounds> mChanges{};
        };

        /** Starts it. Without worker threads it is done at once. */
        MKT_NODISCARD static auto Start( CreateInfo createInfo ) -> eastl::shared_ptr<NavigationBuild>;

        explicit NavigationBuild( CreateInfo createInfo );

        /** Nobody wants the rest. */
        auto Cancel() -> void;

        /** The tiles that were finished since the last call. */
        MKT_NODISCARD auto TakeTiles() -> eastl::vector<NavigationTile>;

        /** Whether all of them are finished. Some may be left to take. */
        MKT_NODISCARD auto IsFinished() const -> bool;

        /** Once the tiles are known, which is before the first of them is finished. */
        MKT_NODISCARD auto IsPlanned() const -> bool;
        MKT_NODISCARD auto GetTileCells() const -> core::u32 { return mTileCells; }
        MKT_NODISCARD auto IsTooLarge() const -> bool { return mIsTooLarge; }

        /** From 0 to 1. */
        MKT_NODISCARD auto GetProgress() const -> core::f32;

        /** How many tiles are made, without those that fit already. */
        MKT_NODISCARD auto GetTileCount() const -> core::usize { return mTasks.size(); }

        /** Whether there was a file and it says the same as the surface does when this is finished. */
        MKT_NODISCARD auto IsLikeFile() const -> bool { return mIsLikeFile; }

    private:
        // [Internal types]
        struct Task {
            NavigationTileKey mKey{};
            core::u64 mHash{};
            eastl::vector<core::u32> mShapes{};
        };

        /** The triangles of a large mesh by the tiles they are near to. */
        struct MeshTiles {
            NavigationTileKey mFirst{};
            core::uint2 mSize{};
            eastl::vector<core::u32> mStarts{}; /**< by tile, and the end */
            eastl::vector<core::u32> mTriangles{};
        };

        using TileShapes = ankerl::unordered_dense::map<NavigationTileKey, eastl::vector<core::u32>, NavigationTileKeyHash>;

    private:
        /** Does all of it, with as many threads as are free. */
        static auto Run( const eastl::shared_ptr<NavigationBuild> &build ) -> void;

        /** Finds which tiles there are and which of them have to be made. */
        auto Plan() -> void;
        auto PlanPart( eastl::optional<NavigationFile> file ) -> void;
        auto SplitMeshes() -> void;

        /** Makes tiles until there are none left. Several threads at once. */
        auto Work() -> void;
        auto Finish( NavigationTile tile ) -> void;

        MKT_NODISCARD auto FindExtent() const -> NavigationBounds;
        MKT_NODISCARD auto SortShapes( const NavigationBounds &extent ) const -> TileShapes;
        MKT_NODISCARD auto HashTile( const NavigationTileKey &key, eastl::span<const core::u32> shapes ) const -> core::u64;

        /** The tiles that have something to do with a box. */
        MKT_NODISCARD auto GetTiles( const NavigationBounds &bounds ) const -> eastl::pair<NavigationTileKey, NavigationTileKey>;
        MKT_NODISCARD auto GetTileSize() const -> core::f32;

    private:
        CreateInfo mInfo{};

        // Written by Plan, before mIsPlanned.
        core::u32 mTileCells{};
        bool mIsTooLarge{};
        bool mIsLikeFile{};
        eastl::vector<Task> mTasks{};
        ankerl::unordered_dense::map<core::u32, MeshTiles> mMeshes{}; /**< by shape */
        core::u64 mPlanHash{};
        std::atomic_bool mIsPlanned{};

        std::atomic_size_t mNextTask{};
        std::atomic_size_t mFinishedTasks{};
        std::atomic_bool mIsCancelled{};

        std::mutex mTilesMutex{};
        eastl::vector<NavigationTile> mTiles{};
    };
}// namespace mikoto::navigation

#endif// MIKOTO_NAVIGATION_NAVIGATION_TILES_HH
