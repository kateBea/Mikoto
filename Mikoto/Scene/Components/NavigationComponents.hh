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

#ifndef MIKOTO_SCENE_COMPONENTS_NAVIGATION_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_NAVIGATION_COMPONENTS_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/TagsAndLayers.hh>

namespace mikoto::scene {

    inline constexpr core::f32 kNavigationMinRadius{ 0.05f };
    inline constexpr core::f32 kNavigationMinHeight{ 0.1f };
    inline constexpr core::f32 kNavigationMostSlope{ 85.0f };
    inline constexpr core::f32 kNavigationMinSize{ 0.5f };

    /** What a surface looks at. */
    enum class NavigationArea : core::u8 {
        eLevel, /**< all there is */
        eBox,
        eCount
    };

    /**
     * Where can be walked in this world: made from its colliders and terrains, in a 2D world from its tile maps, by
     * workers in the background. What moves and comes to rest somewhere else changes only the tiles around it.
     * It is saved to `<scene>.navigation/<actor id>.mktnav` ( navigation::NavigationSystem ).
     */
    struct NavigationSurfaceComponent {
        NavigationArea mArea{ NavigationArea::eLevel };
        core::float3 mSize{ 40.0f, 10.0f, 40.0f }; /**< of the box, around the actor, along the axes of the world */

        /** Only things on these layers count, a bit each. */
        core::u32 mLayers{ kAllLayers };

        // Who walks on it, in metres.
        core::f32 mRadius{ 0.4f };
        core::f32 mHeight{ 1.8f };
        core::f32 mMostSlope{ 45.0f }; /**< degrees */
        core::f32 mMostStep{ 0.4f };

        /** How finely the level is looked at, in metres; 0 takes a fourth of the radius. */
        core::f32 mCellSize{};

        /** Runtime only: each RequestBuild() raises it, and the system makes all tiles again when it differs from what it last served. */
        core::u32 mBuildRequests{};

        auto RequestBuild() -> void { ++mBuildRequests; }

        auto Sanitize() -> void;
    };

    /**
     * Walks on a surface to where a script tells it to, around walls and around others that walk. It moves the actor's
     * character controller, so that walls hold it; without one a rigid body, and without that the actor itself.
     */
    struct NavigationAgentComponent {
        // How it moves.
        core::f32 mSpeed{ 3.5f };         /**< metres per second */
        core::f32 mAcceleration{ 16.0f }; /**< metres per second, per second */
        core::f32 mTurnSpeed{ 540.0f };   /**< degrees per second it turns to where it walks; 0 leaves it to others */
        core::f32 mStoppingDistance{ 0.1f }; /**< from its target, in metres */

        // How large it is, in metres.
        core::f32 mRadius{ 0.4f };
        core::f32 mHeight{ 1.8f };
        core::f32 mFeet{}; /**< how far they are under the middle of an actor without a character controller */

        bool mAvoidsOthers{ true };

        // Runtime only.

        /** Where it goes, in the world. */
        eastl::optional<core::double3> mTarget{};

        // What the system says about it.
        core::float3 mVelocity{};
        core::f32 mRemaining{}; /**< metres to the target */
        bool mHasArrived{};
        bool mIsOnSurface{};
        bool mIsDriven{}; /**< whether its velocity is the agent's */

        auto MoveTo( const core::double3 &target ) -> void;
        auto Stop() -> void;

        /** Forgets all that is runtime only. */
        auto Reset() -> void;

        auto Sanitize() -> void;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_NAVIGATION_COMPONENTS_HH
