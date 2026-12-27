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

#include <algorithm>

#include <glm/glm.hpp>

#include <Scene/Components/ReflectionProbeComponent.hh>

namespace mikoto::scene {

    static constexpr core::u32 kReflectionProbeFaceSizes[]{ 128, 256, 512 };

    // A far plane at least this far beyond the near one keeps the depth range valid.
    static constexpr core::f32 kMinPlaneGap{ 0.01f };

    template<typename Enum>
    static auto ClampEnum( Enum value, Enum fallback ) -> Enum {
        return static_cast<core::u32>( value ) < static_cast<core::u32>( Enum::eCount ) ? value : fallback;
    }

    auto GetReflectionProbeFaceSize( ReflectionProbeResolution resolution ) -> core::u32 {
        return kReflectionProbeFaceSizes[static_cast<core::usize>( ClampEnum( resolution, ReflectionProbeResolution::e256 ) )];
    }

    auto ReflectionProbeComponent::Sanitize() -> void {
        mShape = ClampEnum( mShape, ReflectionProbeShape::eBox );
        mMode = ClampEnum( mMode, ReflectionProbeMode::eBaked );
        mRefresh = ClampEnum( mRefresh, ReflectionProbeRefresh::eOnLoad );
        mTimeSlicing = ClampEnum( mTimeSlicing, ReflectionProbeTimeSlicing::eIndividualFaces );
        mResolution = ClampEnum( mResolution, ReflectionProbeResolution::e256 );

        mProxySize = glm::max( mProxySize, core::float3{ kReflectionProbeMinSize } );
        mInfluenceSize = glm::max( mInfluenceSize, core::float3{ kReflectionProbeMinSize } );
        mProxyRadius = std::max( mProxyRadius, kReflectionProbeMinSize );
        mInfluenceRadius = std::max( mInfluenceRadius, kReflectionProbeMinSize );
        mBlendDistance = std::max( mBlendDistance, 0.0f );
        mNearPlane = std::max( mNearPlane, kReflectionProbeMinSize );
        mFarPlane = std::max( mFarPlane, mNearPlane + kMinPlaneGap );
        mIntensity = std::max( mIntensity, 0.0f );
        mSkyVisibility = std::clamp( mSkyVisibility, 0.0f, 1.0f );
    }
}// namespace mikoto::scene
