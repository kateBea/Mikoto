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

#ifndef MIKOTO_SCENE_COMPONENTS_SPRING_ARM_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_SPRING_ARM_COMPONENT_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    /** The shortest arm, and how far pitch may turn before the view flips. */
    inline constexpr core::f32 kSpringArmMinLength{ 0.1f };
    inline constexpr core::f32 kSpringArmPitchLimit{ 89.0f };
    inline constexpr core::f32 kSpringArmRollLimit{ 180.0f };

    /** Orbit and Zoom steps at a speed of 1. */
    inline constexpr core::f32 kOrbitDegreesPerPixel{ 0.15f };
    inline constexpr core::f32 kZoomMetresPerNotch{ 0.5f };

    /**
     * A third-person follow camera ( Unreal's Spring Arm, Cinemachine's Third Person Follow ). On a
     * camera actor, it holds the camera at the end of an arm behind a target actor: over one
     * shoulder, so the target sits to the side and the screen's centre is the world ahead; pulled in
     * by walls ( a sphere swept against static colliders ); trailing the target a little. Yaw and
     * Pitch turn the arm; scripts drive them with Orbit and Zoom. While Aiming the framing blends
     * closer and tighter. The SpringArmSystem moves the camera in Play.
     */
    struct SpringArmComponent {
        core::u64 mTarget{};           /**< the followed actor ( TagComponent guid ); 0 follows nothing */
        core::f32 mPivotHeight{ 1.6f }; /**< metres above the target's origin the arm turns about */

        /** The arm's length ( zoom ) and its range, in metres. */
        core::f32 mArmLength{ 4.0f };
        core::f32 mMinArmLength{ 1.5f };
        core::f32 mMaxArmLength{ 8.0f };

        /** The arm's angles in degrees: the starting view, turned by scripts; and the pitch range. */
        core::f32 mYaw{};
        core::f32 mPitch{ -15.0f };
        core::f32 mMinPitch{ -70.0f };
        core::f32 mMaxPitch{ 60.0f };
        core::f32 mRoll{}; /**< degrees about the view axis ( a Dutch angle ); positive leans the view right */

        /**
         * Orbit turns kOrbitDegreesPerPixel per mouse pixel and Zoom kZoomMetresPerNotch per wheel
         * notch, each times these.
         */
        core::f32 mRotationSpeed{ 1.0f };
        core::f32 mZoomSensitivity{ 1.0f };

        /**
         * Over the shoulder: metres right of the pivot ( left on the left shoulder ), and the
         * pivot's extra height when zoomed all the way in and out.
         */
        core::f32 mShoulderOffset{ 0.6f };
        core::f32 mHeightNear{};
        core::f32 mHeightFar{ 0.3f };
        bool mRightShoulder{ true };
        bool mAutoSwapShoulder{ true };     /**< move to the open side while a wall blocks the shoulder */
        core::f32 mShoulderSwapTime{ 0.25f }; /**< seconds to cross to the other side */

        /**
         * A sphere of this radius, swept from the pivot to the camera against static colliders,
         * shortens the arm.
         */
        bool mCollision{ true };
        core::f32 mProbeRadius{ 0.2f };

        /** How fast the pivot catches up with the target, per second; 0 follows it rigidly. */
        core::f32 mFollowSpeed{ 12.0f };

        /** The framing while aiming, blended in over mAimBlendTime seconds. */
        core::f32 mAimArmLength{ 1.6f };
        core::f32 mAimShoulderOffset{ 0.75f };
        core::f32 mAimFieldOfView{ 45.0f };
        core::f32 mAimBlendTime{ 0.2f };

        /** The camera's vertical field of view in degrees; 0 keeps the camera component's own. */
        core::f32 mFieldOfView{};

        /** Runtime only, not saved: scripts set it while the aim input is held. */
        bool mAiming{};

        /** Turns the arm by a mouse movement in pixels, scaled by mRotationSpeed. */
        auto Orbit( const core::float2 &mouseDelta ) -> void;

        /** Lengthens the arm by @p notches of the wheel ( positive zooms in ), scaled by mZoomSensitivity. */
        auto Zoom( core::f32 notches ) -> void;

        auto SwapShoulder() -> void { mRightShoulder = !mRightShoulder; }

        /** Clamps lengths, angles and times to valid values. */
        auto Sanitize() -> void;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_SPRING_ARM_COMPONENT_HH
