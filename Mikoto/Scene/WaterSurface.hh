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

#ifndef MIKOTO_SCENE_WATER_SURFACE_HH
#define MIKOTO_SCENE_WATER_SURFACE_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class WaterSimulationComponent;

    struct WaterSurfaceSample {
        core::float3 mPoint{};// On the surface, straight above or below the query.
        core::float3 mNormal{ 0.0f, 1.0f, 0.0f };
    };

    /** The simulated water surface at a world position, for physics and gameplay.
     *
     * Sum-of-sines and Gerstner water are evaluated exactly as the renderer does
     * ( EvaluateWater in base/Water_Helpers.slang; keep both in sync ). Gerstner waves move
     * the surface sideways, so the rest position under the query is found by fixed-point steps.
     * FFT water has no CPU copy of its displacement yet: nullopt, and callers use the plane.
     *
     * @param world The water entity's world transform; its local XZ is the water plane.
     */
    MKT_NODISCARD auto SampleWaterSurface( const WaterSimulationComponent &simulation, const core::float4x4 &world,
        const core::float3 &position ) -> eastl::optional<WaterSurfaceSample>;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_WATER_SURFACE_HH
