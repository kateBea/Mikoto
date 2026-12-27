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

#include <Renderer/Core/LightMeter.hh>
#include <Renderer/Core/LightUnits.hh>

#include <Scene/Exposure.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    static constexpr f32 kMiddleGrey{ 0.18f };
    static constexpr f32 kDarkest{ 1.0e-12f };

    // One color per stop, the first for everything darker, the last for everything brighter.
    static constexpr i32 kFirstStop{ -6 };
    static constexpr float3 kStopColors[]{
        { 0.02f, 0.00f, 0.05f },
        { 0.10f, 0.00f, 0.30f },
        { 0.00f, 0.03f, 0.60f },
        { 0.00f, 0.25f, 0.60f },
        { 0.03f, 0.05f, 0.06f },
        { 0.10f, 0.10f, 0.10f },
        { 0.03f, 0.40f, 0.05f },
        { 0.60f, 0.25f, 0.28f },
        { 0.45f, 0.45f, 0.45f },
        { 0.90f, 0.80f, 0.05f },
        { 1.00f, 0.30f, 0.00f },
        { 1.00f, 0.00f, 0.00f },
    };

    auto GetEvOfLuminance( const f32 nits ) -> f32 {
        // Exposed for EV 0, middle grey is this bright.
        const auto grey{ kMiddleGrey / ( scene::GetExposureScale( 0.0f, 0.0f ) * kPhotometricScale ) };
        return std::log2( glm::max( nits, kDarkest ) / grey );
    }

    auto GetStopsOverMiddleGrey( const f32 nits, const f32 exposure ) -> f32 {
        return std::log2( glm::max( nits * kPhotometricScale * exposure, kDarkest ) / kMiddleGrey );
    }

    auto GetExposureColor( const f32 stops ) -> float3 {
        const auto index{ static_cast<i32>( std::floor( stops + 0.5f ) ) - kFirstStop };
        return kStopColors[glm::clamp( index, 0, static_cast<i32>( std::size( kStopColors ) ) - 1 )];
    }
}// namespace mikoto::renderer
