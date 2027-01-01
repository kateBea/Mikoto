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

#ifndef MIKOTO_NAVIGATION_NAVIGATION_MESH_HH
#define MIKOTO_NAVIGATION_NAVIGATION_MESH_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <DetourCrowd.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Navigation/NavigationTiles.hh>

namespace mikoto::navigation {

    /** A place on a surface. */
    struct NavigationPoint {
        dtPolyRef mPolygon{};
        core::float3 mPosition{};
    };

    /** Where can be walked: the tiles of a surface, put together by Detour. In the space of the level. Main thread. */
    class NavigationMesh final {
    public:
        /** An edge of a polygon, and whether the surface ends there. */
        using EdgeVisitor = eastl::function<void( const core::float3 &from, const core::float3 &to, bool isOuter )>;

        NavigationMesh( const NavigationSettings &settings, core::u32 tileCells );

        NavigationMesh( const NavigationMesh & ) = delete;
        auto operator=( const NavigationMesh & ) -> NavigationMesh & = delete;

        /** Takes the place of the tile that was there. */
        auto SetTile( const NavigationTile &tile ) -> void;

        /** The place of the surface nearest to a point, no farther away than that many metres along an axis. */
        MKT_NODISCARD auto FindNearest( const core::float3 &point, core::f32 reach ) const -> eastl::optional<NavigationPoint>;

        /** The corners of the shortest way, its ends included; empty if there is none all the way. */
        MKT_NODISCARD auto FindPath( const core::float3 &from, const core::float3 &to, core::f32 reach ) const -> eastl::vector<core::float3>;

        /** Any place that can be walked to from a point, within a distance of it. */
        MKT_NODISCARD auto FindRandom( const core::float3 &middle, core::f32 radius, core::f32 reach ) const -> eastl::optional<core::float3>;

        /** As it can be given to SetTile again; empty where nobody walks. */
        MKT_NODISCARD auto GetTile( const NavigationTileKey &key ) const -> eastl::vector<core::ubyte>;
        MKT_NODISCARD auto GetTileCount() const -> core::usize { return mTiles.size(); }

        /** The edges of the tiles that are not farther away than that. */
        auto VisitEdges( const core::float3 &middle, core::f32 distance, const EdgeVisitor &visit ) const -> void;

        MKT_NODISCARD auto GetNative() const -> dtNavMesh & { return *mMesh; }
        MKT_NODISCARD auto GetQuery() const -> dtNavMeshQuery & { return *mQuery; }
        MKT_NODISCARD auto GetFilter() const -> const dtQueryFilter & { return mFilter; }

        MKT_NODISCARD auto GetSettings() const -> const NavigationSettings & { return mSettings; }
        MKT_NODISCARD auto GetTileCells() const -> core::u32 { return mTileCells; }

        ~NavigationMesh() = default;

    private:
        // [Internal types]
        struct Free {
            auto operator()( dtNavMesh *mesh ) const -> void { dtFreeNavMesh( mesh ); }
            auto operator()( dtNavMeshQuery *query ) const -> void { dtFreeNavMeshQuery( query ); }
        };

    private:
        NavigationSettings mSettings{};
        core::u32 mTileCells{};

        eastl::unique_ptr<dtNavMesh, Free> mMesh{};
        eastl::unique_ptr<dtNavMeshQuery, Free> mQuery{};
        dtQueryFilter mFilter{};

        ankerl::unordered_dense::set<NavigationTileKey, NavigationTileKeyHash> mTiles{}; /**< with polygons */
    };

    /** Somebody who walks, as of now. */
    struct NavigationWalker {
        core::float3 mFeet{}; /**< where it stands, wherever the crowd wanted it to be */
        core::f32 mRadius{ 0.4f };
        core::f32 mHeight{ 1.8f };

        core::f32 mSpeed{ 3.5f };         /**< metres per second */
        core::f32 mAcceleration{ 12.0f }; /**< metres per second, per second */
        bool mAvoidsOthers{ true };

        eastl::optional<core::float3> mTarget{};
        core::f32 mStoppingDistance{}; /**< from the target, in metres */
    };

    /** What a walker should do next. */
    struct NavigationStride {
        bool mIsOnSurface{};
        bool mHasArrived{};
        core::float3 mPosition{};    /**< where it should be after this update */
        core::float3 mVelocity{};    /**< which takes it there */
        core::f32 mRemaining{};      /**< metres to its target */
    };

    /**
     * Everybody who walks on a surface. Detour's crowd finds their ways, a few steps of the search in each update, and
     * has them make room for each other. Something else moves them, and says where they got to.
     */
    class NavigationCrowd final {
    public:
        using PathVisitor = eastl::function<void( core::u64 id, eastl::span<const core::float3> path )>;

        explicit NavigationCrowd( NavigationMesh &mesh );

        NavigationCrowd( const NavigationCrowd & ) = delete;
        auto operator=( const NavigationCrowd & ) -> NavigationCrowd & = delete;

        /** Before each update, for everybody. Somebody new joins. */
        auto SetWalker( core::u64 id, const NavigationWalker &walker ) -> void;

        /** Forgets those that were not set since the last update, and says what the others do in the next seconds. */
        auto Update( core::f32 seconds ) -> void;

        /** Null for somebody it does not know. */
        MKT_NODISCARD auto FindStride( core::u64 id ) const -> const NavigationStride *;

        /** Where everybody is who has a target, and the next corners of their ways. */
        auto VisitPaths( const PathVisitor &visit ) const -> void;

        ~NavigationCrowd() = default;

    private:
        // [Internal types]
        struct Member {
            NavigationWalker mWalker{};
            NavigationStride mStride{};
            bool mIsSet{};
            core::i32 mAgent{ -1 }; /**< Detour's; less than 0 while it is nowhere near the surface */
            eastl::optional<core::float3> mRequested{}; /**< the target that Detour knows */
            core::f32 mHeldUp{};    /**< seconds it has hardly moved */
        };

        struct Free {
            auto operator()( dtCrowd *crowd ) const -> void { dtFreeCrowd( crowd ); }
        };

    private:
        /** More room, or for larger ones. Everybody joins again. */
        auto MakeRoom() -> void;
        auto Place( core::u64 id, Member &member ) -> void;
        auto Aim( Member &member ) -> void;
        auto Leave( Member &member ) -> void;
        auto Read( Member &member, core::f32 seconds ) -> void;

        /** Whether somebody it touches has arrived where it wants to go, and there is no room to get closer. */
        MKT_NODISCARD auto IsQueuedUp( const Member &member, const dtCrowdAgent &agent ) const -> bool;

    private:
        NavigationMesh &mMesh;
        eastl::unique_ptr<dtCrowd, Free> mCrowd{};
        core::u32 mMost{};
        core::f32 mLargest{};

        ankerl::unordered_dense::map<core::u64, Member> mMembers{};
        eastl::vector<core::u64> mByAgent{};
    };
}// namespace mikoto::navigation

#endif// MIKOTO_NAVIGATION_NAVIGATION_MESH_HH
