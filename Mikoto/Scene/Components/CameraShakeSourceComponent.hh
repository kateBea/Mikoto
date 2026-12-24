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

#ifndef MIKOTO_SCENE_COMPONENTS_CAMERA_SHAKE_SOURCE_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_CAMERA_SHAKE_SOURCE_COMPONENT_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/CameraShake.hh>

namespace mikoto::scene {

    /**
     * A place that shakes the camera ( Unreal's Camera Shake Source ): an explosion, a passing
     * train, an engine room. Its shake plays when it starts ( Play on start ) or when a script calls
     * CameraShakeSource.Play, and reaches the main camera at full strength within Inner radius,
     * fading to nothing at Outer radius. An Outer radius of 0 shakes the camera wherever it is.
     */
    struct CameraShakeSourceComponent {
        CameraShake mShake{ MakeDefaultCameraShake() };
        core::f32 mScale{ 1.0f };
        core::f32 mInnerRadius{ 5.0f }; /**< metres of full strength */
        core::f32 mOuterRadius{ 20.0f }; /**< metres where it fades out; 0 reaches everywhere */
        core::f32 mFalloff{ 1.0f };    /**< the fade's exponent: 1 is linear, higher drops faster */
        bool mPlayOnStart{};

        auto operator==( const CameraShakeSourceComponent &other ) const -> bool = default;

        /** How strongly the shake reaches a camera @p distance metres away, 0 to 1. */
        MKT_NODISCARD auto GetAttenuation( core::f32 distance ) const -> core::f32;

        /** Keeps radii, scale and falloff non-negative and the shake valid. */
        auto Sanitize() -> void;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_CAMERA_SHAKE_SOURCE_COMPONENT_HH
