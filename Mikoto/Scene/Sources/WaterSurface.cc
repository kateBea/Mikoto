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

#include <glm/gtc/constants.hpp>

#include <Scene/Component.hh>
#include <Scene/WaterSurface.hh>

namespace mikoto::scene {
    // Gerstner crests move the surface at most steepness / frequency sideways: a few
    // contraction steps find the rest position well below a millimetre.
    static constexpr core::u32 kRestPositionSteps{ 4 };

    struct WaveSum {
        core::float3 mOffset{};// Height in y, horizontal displacement in x and z.
        core::float3 mTangentX{ 1.0f, 0.0f, 0.0f };
        core::float3 mTangentZ{ 0.0f, 0.0f, 1.0f };
    };

    // The renderer's wave records ( WaterSimulationModule ) and EvaluateWater, on the CPU.
    MKT_NODISCARD static auto SumWaves( const WaterSimulationComponent &simulation, const core::float2 &rest ) -> WaveSum {
        WaveSum sum{};
        const auto &waves{ simulation.GetWaves() };
        const auto count{ static_cast<core::f32>( waves.size() ) };
        const bool gerstner{ simulation.GetType() == WaterSimulationType::eGerstner };

        for ( const auto &wave: waves ) {
            const float frequency{ glm::two_pi<float>() / wave.mWavelength };
            const float horizontal{ glm::min( wave.mAmplitude, simulation.GetSteepness() / ( frequency * count ) ) };
            const float offset{ static_cast<float>( std::remainder(
                wave.mPhaseOffset - static_cast<double>( frequency ) * wave.mSpeed * simulation.GetTime(), glm::two_pi<double>() ) ) };
            const float phase{ frequency * glm::dot( wave.mDirection, rest ) + offset };
            const float sine{ glm::sin( phase ) };
            const float cosine{ glm::cos( phase ) };

            sum.mOffset.y += wave.mAmplitude * sine;
            const float slope{ wave.mAmplitude * frequency * cosine };
            sum.mTangentX.y += wave.mDirection.x * slope;
            sum.mTangentZ.y += wave.mDirection.y * slope;

            if ( gerstner ) {
                sum.mOffset.x += horizontal * wave.mDirection.x * cosine;
                sum.mOffset.z += horizontal * wave.mDirection.y * cosine;
                const float compression{ horizontal * frequency * sine };
                sum.mTangentX.x -= compression * wave.mDirection.x * wave.mDirection.x;
                sum.mTangentX.z -= compression * wave.mDirection.x * wave.mDirection.y;
                sum.mTangentZ.x -= compression * wave.mDirection.y * wave.mDirection.x;
                sum.mTangentZ.z -= compression * wave.mDirection.y * wave.mDirection.y;
            }
        }

        return sum;
    }

    auto SampleWaterSurface( const WaterSimulationComponent &simulation, const core::float4x4 &world,
        const core::float3 &position ) -> eastl::optional<WaterSurfaceSample> {
        if ( simulation.GetType() == WaterSimulationType::eFastFourierTransform ) {
            return eastl::nullopt;
        }

        const auto local{ core::float3{ glm::inverse( world ) * core::float4{ position, 1.0f } } };
        const core::float2 target{ local.x, local.z };
        core::float2 rest{ target };
        WaveSum sum{ SumWaves( simulation, rest ) };

        for ( core::u32 step{}; step < kRestPositionSteps; ++step ) {
            rest = target - core::float2{ sum.mOffset.x, sum.mOffset.z };
            sum = SumWaves( simulation, rest );
        }

        const core::float3 surface{ rest.x + sum.mOffset.x, sum.mOffset.y, rest.y + sum.mOffset.z };
        const auto normal{ glm::normalize( glm::cross( sum.mTangentZ, sum.mTangentX ) ) };
        const auto normalMatrix{ glm::transpose( glm::inverse( core::float3x3{ world } ) ) };

        return WaterSurfaceSample{
            .mPoint = core::float3{ world * core::float4{ surface, 1.0f } },
            .mNormal = glm::normalize( normalMatrix * normal ),
        };
    }
}// namespace mikoto::scene
