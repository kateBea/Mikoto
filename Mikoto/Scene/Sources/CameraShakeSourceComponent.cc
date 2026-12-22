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

#include <cmath>

#include <glm/glm.hpp>

#include <Scene/Components/CameraShakeSourceComponent.hh>

namespace mikoto::scene {

    // Full inside the inner radius, none past the outer, between them ( 1 - x )^falloff with x the
    // way from inner to outer ( Unreal's attenuation ).
    auto CameraShakeSourceComponent::GetAttenuation( core::f32 distance ) const -> core::f32 {
        if ( mOuterRadius <= 0.0f || distance <= mInnerRadius ) {
            return 1.0f;
        }

        if ( distance >= mOuterRadius || mOuterRadius <= mInnerRadius ) {
            return 0.0f;
        }

        const auto x{ ( distance - mInnerRadius ) / ( mOuterRadius - mInnerRadius ) };
        return std::pow( 1.0f - x, mFalloff );
    }

    auto CameraShakeSourceComponent::Sanitize() -> void {
        mScale = glm::max( mScale, 0.0f );
        mInnerRadius = glm::max( mInnerRadius, 0.0f );
        mOuterRadius = glm::max( mOuterRadius, 0.0f );
        mFalloff = glm::max( mFalloff, 0.0f );
        mShake.Sanitize();
    }
}// namespace mikoto::scene
