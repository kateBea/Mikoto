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

#ifndef MIKOTO_PHYSICS_PHYSICS_DEBUG_RENDERER_HH
#define MIKOTO_PHYSICS_PHYSICS_DEBUG_RENDERER_HH

#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::physics {

    /** What the physics debug view draws of vehicles ( VehicleDebugDraw.hh ), always over the picture. */
    struct VehicleDebugDrawSettings {
        bool mEnabled{ false };

        bool mWheels{ true };
        bool mSuspension{ true };
        bool mContacts{ true };
        bool mForces{ true };
        bool mMotion{ true };  /**< the center of mass and the velocity */
        bool mNumbers{ true }; /**< beside the picture, for a view that has room for them */
    };

    /** What the physics debug view draws. */
    struct PhysicsDebugDrawSettings {
        bool mEnabled{ false };
        bool mSelectedOnly{ false };
        core::u64 mSelectedEntity{};

        // What to draw.
        bool mShapes{ true };
        bool mBoundingBoxes{ false };
        bool mBodyAxes{ false };
        bool mCenterOfMass{ false };
        bool mVelocities{ false };
        bool mConstraints{ false };
        bool mConstraintLimits{ false };
        bool mConstraintFrames{ false };
        bool mContactPoints{ false }; /**< 2D worlds */

        VehicleDebugDrawSettings mVehicles{}; /**< also without mEnabled */

        // How to draw it.
        bool mShowThroughGeometry{ false };
        float mLineWidth{ 1.0f };
    };

    /** Where a physics world draws its debug view. Positions are absolute, in double
     * precision; the renderer makes them relative to the world's origin. Colours are linear
     * RGBA in [0, 1].
     */
    class IPhysicsDebugRenderer {
    public:
        virtual auto DrawLine( const core::double3 &from, const core::double3 &to, const core::float4 &color ) -> void = 0;
        virtual auto DrawTriangle( const core::double3 &a, const core::double3 &b, const core::double3 &c, const core::float4 &color ) -> void = 0;
        virtual auto DrawText3D( const core::double3 &position, eastl::string_view text, const core::float4 &color, core::f32 height ) -> void = 0;

        virtual ~IPhysicsDebugRenderer() = default;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_DEBUG_RENDERER_HH
