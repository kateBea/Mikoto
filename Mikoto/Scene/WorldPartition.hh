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

// =================================================
// World partition: the scene is authored as one world and split into square
// cells on the XZ plane. Hierarchies that stream ( StreamingComponent, or the automatic rule )
// live in their root's cell; the rest is always loaded. While playing, cells near the
// streaming sources ( the main camera and characters ) are loaded and the far ones unloaded.
// A hierarchy that moves belongs to the cell it is in, and comes back where it was left; one that
// never left its cell comes back as authored.
// Cooking writes each cell to its own file beside the scene; a runtime that loads a scene with
// a current cook leaves the streamed hierarchies out and reads cells on worker threads.
// References: Unreal Engine World Partition ( runtime grid, spatially loaded actors ) and
// Rouwe, "Architecting Jolt Physics for Horizon Forbidden West", GDC 2022 ( 256 m tiles, a
// 3 × 3 block around the player at full detail ).
// =================================================

#ifndef MIKOTO_SCENE_WORLD_PARTITION_HH
#define MIKOTO_SCENE_WORLD_PARTITION_HH

#include <atomic>

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <entt/entt.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Scene/ActorArchive.hh>
#include <Scene/FarGroves.hh>

namespace mikoto::scene {

    class World;
    class Actor;

    /** A world's grid and streaming distances, saved with the scene. */
    struct WorldPartitionSettings {
        static constexpr core::f64 kMinimumCellSize{ 1.0 };

        /**
         * Horizon's tile size. The load radius covers the 3 × 3 block around a source; the
         * unload radius is larger, so a source moving along a cell edge does not reload it.
         */
        core::f64 mCellSize{ 256.0 };
        core::f64 mLoadRadius{ 384.0 };
        core::f64 mUnloadRadius{ 512.0 };

        /** Cells instantiated per frame; the rest wait for the next frames. */
        core::u32 mCellsPerFrame{ 2 };

        /** Plants with cards ( asset::Impostor ) in cells that aren't loaded, up to this many meters away. */
        core::f64 mFarRadius{ 2000.0 };
        bool mFarCardsEnabled{ true };

        bool mEnabled{};

        auto Sanitize() -> void;

        auto Serialize( yaml::Emitter &out ) const -> void;
        MKT_NODISCARD static auto Deserialize( const yaml::Node &node ) -> WorldPartitionSettings;

        auto operator==( const WorldPartitionSettings &other ) const -> bool = default;
    };

    /** Integer coordinates of a cell: cell ( x, z ) spans [ x, x + 1 ) × [ z, z + 1 ) cell sizes. */
    struct CellCoordinates {
        core::i32 mX{};
        core::i32 mZ{};

        /** The cell a position lies in. */
        MKT_NODISCARD static auto Of( const core::double3 &position, core::f64 cellSize ) -> CellCoordinates;

        /** Horizontal distance from @p position to the nearest point of the cell, zero inside. */
        MKT_NODISCARD auto DistanceTo( const core::double3 &position, core::f64 cellSize ) const -> core::f64;

        MKT_NODISCARD auto GetKey() const -> core::u64;

        auto operator==( const CellCoordinates &other ) const -> bool = default;
    };

    /** The cell files of one scene, as WorldPartition::Cook wrote them. */
    struct CookedCells {
        /** A cell of the grid and the file that holds its actors. */
        struct Cell {
            CellCoordinates mCoordinates{};
            filesystem::Path mFile{};
            eastl::vector<core::u64> mRoots{};
        };

        core::u64 mSignature{}; /**< of the scene document the cells were cut from */
        eastl::vector<Cell> mCells{};
    };

    /** What streaming of the world is doing. */
    struct WorldPartitionStatistics {
        core::usize mCells{};
        core::usize mLoadedCells{};
        core::usize mPendingLoads{};
        core::usize mReadingCells{}; /**< cell files being read on worker threads */
        core::usize mStreamedActors{}; /**< Root hierarchies kept in cells. */
        core::usize mMovedActors{};   /**< of those, the ones that left their first cell or were spawned */
        core::f64 mLastUpdateMilliseconds{};
    };

    /** The cells of one playing world. Owned by the world partition system. */
    class WorldPartition final {
    public:
        /** Splits the streamed hierarchies of @p world into cells, then unloads the cells
         * farther than the load radius from every source. The world must be playing: the
         * hierarchies of unloaded cells are destroyed until a source comes near.
         */
        auto Build( World &world, eastl::span<const core::double3> sources ) -> void;

        /** Loads the cells near @p sources ( nearest first, within the per-frame budget ) and
         * unloads those beyond the unload radius of every source. Hierarchies that crossed into
         * another cell are kept as they are, the rest start from their authored state again.
         */
        auto Update( World &world, eastl::span<const core::double3> sources ) -> void;

        auto Clear() -> void;

        MKT_NODISCARD auto IsBuilt() const -> bool;
        MKT_NODISCARD auto GetStatistics() const -> const WorldPartitionStatistics &;

        /** The loaded hierarchies that are not in the cell they were placed in. */
        MKT_NODISCARD auto GetMovedRoots() const -> eastl::vector<core::u64>;

        /** What stands in all cells, loaded or not; empty when it isn't shown. */
        MKT_NODISCARD auto GetFarGroves() const -> const FarGroves &;
        /** Counts up with every other set of groves. */
        MKT_NODISCARD auto GetFarGrovesRevision() const -> core::u64;
        /** Where the pictures of whole groves lie. */
        MKT_NODISCARD auto GetFarDirectory() const -> const filesystem::Path &;
        MKT_NODISCARD auto IsCellLoaded( core::u64 key ) const -> bool;
        MKT_NODISCARD auto GetSettings() const -> const WorldPartitionSettings &;

        /** Whether the hierarchy under @p root streams with its cell. */
        MKT_NODISCARD static auto IsSpatiallyLoaded( const World &world, const Actor &root ) -> bool;

        /** Where streaming happens from: the main camera and every character controller, as
         * absolute world positions; the world's origin when it has neither.
         */
        MKT_NODISCARD static auto GetSources( const World &world ) -> eastl::vector<core::double3>;

        /** Writes every non-empty cell of @p world to its own file in GetCookDirectory( @p sceneFile ),
         * plus an index tagged with the signature of the scene file as saved. Save the scene first:
         * the cells are cut from the live world. @return The number of cells written.
         */
        static auto Cook( const World &world, const filesystem::Path &sceneFile ) -> core::usize;

        /** The groves of a world that isn't playing, as cooking saves them. */
        MKT_NODISCARD static auto CollectFarGroves( const World &world ) -> FarGroves;

        /** The cooked cells of @p sceneFile, if they were cut from a document with @p signature. */
        MKT_NODISCARD static auto ReadCooked( const filesystem::Path &sceneFile, core::u64 signature ) -> eastl::optional<CookedCells>;

        /** A hash of a scene document that skips asset paths, which packaging rewrites. */
        MKT_NODISCARD static auto GetSignature( const yaml::Node &document ) -> core::u64;

        /** Where the cells of @p sceneFile are cooked: the file name plus ".cells". */
        MKT_NODISCARD static auto GetCookDirectory( const filesystem::Path &sceneFile ) -> filesystem::Path;

    private:
        // [Internal types]

        /** One cell file read on a worker; the main thread polls mDone. */
        struct CellRead {
            std::atomic<bool> mDone{};
            ActorArchive mArchive{};
            eastl::string mError{};
        };

        /** Moved hierarchies of an unloaded cell, as they were when it unloaded. */
        struct StoredActors {
            ActorArchive mArchive{};
            core::usize mCount{};
        };

        /** A loaded streamed hierarchy and the cell it belongs to. */
        struct Member {
            core::u64 mCell{};
            core::u64 mRevision{};// of its world transform when it was last looked at
            entt::entity mEntity{ entt::null };
            bool mMoved{};
        };

        struct Cell {
            CellCoordinates mCoordinates{};

            // Where it is read from.
            ActorArchive mArchive{};           // kept after the first read, so reloading needs no disk
            filesystem::Path mFile{};          // cooked cell file, empty for cells split in memory
            eastl::shared_ptr<CellRead> mRead{};// in flight

            // What it created.
            eastl::vector<core::u64> mRoots{}; // Loaded root actors; empty while unloaded.
            core::usize mRootCount{};
            bool mLoaded{};

            // What moved in. A moved actor can be here before the cell itself has loaded.
            eastl::vector<core::u64> mMoved{};
            eastl::vector<StoredActors> mStored{};

            MKT_NODISCARD auto IsEmpty() const -> bool;
            MKT_NODISCARD auto CanLoad() const -> bool;
        };

    private:
        // [Internal usage]
        auto FinishReads() -> void;
        auto BeginRead( Cell &cell ) -> void;
        auto Load( World &world, Cell &cell ) -> void;
        auto Unload( World &world, Cell &cell ) -> void;

        auto UpdateStatistics() -> void;

        /** Moves the hierarchies that crossed an edge to the cell they are in, and takes in the
         * ones spawned with the Spatial policy.
         */
        auto FollowActors( World &world ) -> void;

        /** Makes @p root a hierarchy of the cell at @p coordinates, which is created if needed. */
        auto Join( World &world, const CellCoordinates &coordinates, core::u64 root, bool moved ) -> void;

        MKT_NODISCARD auto GetDistance( const Cell &cell, eastl::span<const core::double3> sources ) const -> core::f64;

    private:
        ankerl::unordered_dense::map<core::u64, Cell> mCells{};
        ankerl::unordered_dense::map<core::u64, Member> mMembers{};// by root, only the loaded ones
        WorldPartitionSettings mSettings{};
        WorldPartitionStatistics mStatistics{};
        bool mBuilt{};

        FarGroves mFarGroves{};
        filesystem::Path mFarDirectory{};
        core::u64 mFarGrovesRevision{};
    };

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_WORLD_PARTITION_HH
