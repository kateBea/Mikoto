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

#ifndef MIKOTO_NAVIGATION_NAVIGATION_SYSTEM_HH
#define MIKOTO_NAVIGATION_NAVIGATION_SYSTEM_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <entt/entity/entity.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Navigation/NavigationLevel.hh>
#include <Navigation/NavigationTiles.hh>

#include <Scene/Components/NavigationComponents.hh>
#include <Scene/WorldSystem.hh>

namespace mikoto::physics {
    struct StillBody;
}

namespace mikoto::navigation {

    class NavigationMesh;
    class NavigationCrowd;

    /** How far a surface is. */
    enum class NavigationState : core::u8 {
        eWaiting,  /**< for the level to come to rest */
        eBuilding,
        eReady,
        eEmpty,    /**< nothing to walk on */
        eTooLarge  /**< a box would help, or larger cells */
    };

    struct NavigationStatus {
        NavigationState mState{ NavigationState::eWaiting };
        core::f32 mProgress{}; /**< of building, from 0 to 1 */
        core::usize mTiles{};
        bool mIsSaved{};
    };

    /**
     * Keeps the surfaces of a world like its level, and has its agents walk on them. Ways can be asked for, too.
     * Places are in the world, whatever its dimension.
     */
    class NavigationSystem final : public scene::WorldSystem {
    public:
        using EdgeVisitor = eastl::function<void( const core::double3 &from, const core::double3 &to, bool isOuter )>;
        using PathVisitor = eastl::function<void( core::u64 actor, eastl::span<const core::double3> corners )>;

        NavigationSystem();

        static auto Register() -> void;
        static auto Unregister() -> void;

        /** Whether surfaces are written beside their scene while it is edited. The editor asks for it. */
        static auto SetKeepsFiles( bool keeps ) -> void;

        auto Attach( scene::World &world ) -> void override;
        auto Detach( scene::World &world ) -> void override;
        auto Update( scene::WorldFrame &frame ) -> void override;
        auto OnClear( scene::World &world ) -> void override;
        auto OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void override;

        /** The edges of the surfaces within a distance. */
        auto VisitEdges( const core::double3 &middle, core::f32 distance, const EdgeVisitor &visit ) const -> void;

        /** The next corners of everybody who walks. */
        auto VisitPaths( const PathVisitor &visit ) const -> void;

        MKT_NODISCARD auto GetPhase() const -> scene::WorldPhase override;

        /** The corners of the shortest way, its ends included; empty if there is none all the way. */
        MKT_NODISCARD auto FindPath( const core::double3 &from, const core::double3 &to ) const -> eastl::vector<core::double3>;

        /** The nearest place where can be walked, at most that far away. */
        MKT_NODISCARD auto FindNearest( const core::double3 &point, core::f32 reach ) const -> eastl::optional<core::double3>;

        /** Any place that can be walked to from a point, within a distance of it. */
        MKT_NODISCARD auto FindRandom( const core::double3 &middle, core::f32 radius ) const -> eastl::optional<core::double3>;

        /** Of the surface on an actor. */
        MKT_NODISCARD auto GetStatus( core::u64 actor ) const -> NavigationStatus;

        ~NavigationSystem() override;

    private:
        // [Internal types]

        /** What is known of something that stands still. */
        struct Obstacle {
            core::u64 mVersion{};
            core::double3 mPosition{};
            core::quat mRotation{ 1, 0, 0, 0 };
            core::u32 mLayer{};

            core::f32 mRest{};  /**< seconds since it moved */
            bool mHasMoved{};   /**< the shapes are those of where it was */
            bool mIsIgnored{};  /**< it walks or drives */
            core::u32 mSeen{};  /**< the look it was last seen at */
            eastl::vector<NavigationShapeHandle> mShapes{};
        };

        struct Surface {
            core::u64 mActor{};
            NavigationPlan mPlan{};
            core::u32 mLayers{};
            core::u32 mBuildRequests{};
            filesystem::Path mFile{};

            eastl::unique_ptr<NavigationMesh> mMesh{};
            eastl::unique_ptr<NavigationCrowd> mCrowd{}; /**< of the mesh: destroyed before it */
            NavigationTileHashes mHashes{};

            eastl::shared_ptr<NavigationBuild> mBuild{};
            core::u32 mBuiltRevision{}; /**< of the level */
            eastl::vector<NavigationBounds> mChanges{};
            NavigationStatus mStatus{};
            bool mIsSaved{};

            ~Surface();
        };

    private:
        /** Makes the surfaces that the components ask for. @return Whether there are any. */
        auto SynchronizeSurfaces( scene::World &world ) -> bool;
        auto Restart( Surface &surface, const NavigationPlan &plan ) -> void;

        /** Finds what changed in the level since the last look. */
        auto Look( scene::World &world, core::f32 seconds ) -> void;
        auto See( scene::World &world, const physics::StillBody &body, core::f32 seconds ) -> void;
        auto SeeTilemaps( scene::World &world, core::f32 seconds ) -> void;
        auto Accept( Obstacle &obstacle, eastl::vector<NavigationShapeHandle> shapes, bool isNew ) -> void;
        auto NoteChange( const Obstacle &obstacle ) -> void;

        auto Build( Surface &surface ) -> void;
        auto TakeTiles( Surface &surface ) -> void;
        auto Save( Surface &surface ) -> void;

        auto MoveAgents( scene::WorldFrame &frame ) -> void;
        auto ForgetAgents( scene::World &world ) -> void;

        /** The surface for somebody of this size at this place; null if there is none. */
        MKT_NODISCARD auto FindSurface( const core::float3 &place, core::f32 radius ) const -> Surface *;

        MKT_NODISCARD auto ToLevel( const core::double3 &place ) const -> core::float3;
        /** @param depth Of a 2D world: what the level doesn't know. */
        MKT_NODISCARD auto ToWorld( const core::float3 &place, core::f64 depth = 0.0 ) const -> core::double3;

    private:
        static inline bool sKeepsFiles{};

        bool mIsFlat{};
        bool mIsPartial{}; /**< parts of the level come and go ( world partition ) */
        core::double3 mOrigin{};

        eastl::vector<eastl::unique_ptr<Surface>> mSurfaces{};

        // The level. Tile maps are no bodies, and their entities may have one as well.
        ankerl::unordered_dense::map<entt::entity, Obstacle> mBodies{};
        ankerl::unordered_dense::map<entt::entity, Obstacle> mTilemaps{};
        core::u32 mLook{};
        core::u32 mRevision{};
        core::f32 mSinceLook{};
        core::f32 mQuiet{}; /**< seconds since the last change */
        core::f32 mRestless{}; /**< seconds since the first change that no surface has */
    };
}// namespace mikoto::navigation

#endif// MIKOTO_NAVIGATION_NAVIGATION_SYSTEM_HH
