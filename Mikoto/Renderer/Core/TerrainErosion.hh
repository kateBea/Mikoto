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

#ifndef MIKOTO_RENDERER_CORE_TERRAIN_EROSION_HH
#define MIKOTO_RENDERER_CORE_TERRAIN_EROSION_HH

#include <span>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    enum class ErosionNoiseMode : core::u32 {
        eBoth,
        eLower,
        eRaise,
    };

    struct ThermalErosionSettings {
        core::f32 mTalusAngle{ 35.0f };// Degrees; slopes below this do not shed soil.
        core::f32 mSurfaceThickness{ 2.0f };// Maximum excavation below the input, metres.

        core::u32 mIterations{ 28 };
        core::f32 mRate{ 0.25f };

        // Noise in how easily soil moves.
        core::f32 mNoiseStrength{ 0.1f };// Spatial variation of soil mobility.
        core::f32 mNoiseScale{ 60.0f };// World metres.
        ErosionNoiseMode mNoiseMode{ ErosionNoiseMode::eBoth };

        core::u32 mSeed{ 1 };
    };

    struct HydraulicErosionSettings {
        // Droplets.
        core::u32 mIterations{ 28 };
        core::u32 mDropletsPerIteration{ 32 };
        core::u32 mMaxDropletSteps{ 40 };
        core::u32 mSeed{ 1 };

        core::f32 mSurfaceThickness{ 2.0f };// Metres below input terrain.

        // Water and the sediment it carries.
        core::f32 mRainAmount{ 1.0f };
        core::f32 mSedimentCapacity{ 4.0f };
        core::f32 mMinimumSlope{ 0.01f };
        core::f32 mInertia{ 0.3f };
        core::f32 mErosionRate{ 0.3f };
        core::f32 mDepositionRate{ 0.3f };
        core::f32 mEvaporation{ 0.04f };

        // Movement of a droplet.
        core::f32 mGravity{ 9.81f };
        core::f32 mInitialSpeed{ 1.0f };
        core::f32 mErosionRadius{ 2.0f };// World metres, independent of grid resolution.
    };

    /** Non-owning local height patch in metres. Masks are [0,1]; masked-out
     *  cells are never modified. Spacing/origin are horizontal world metres.
     *  Thermal transfers conserve soil within the patch. Hydraulic droplets
     *  export any suspended sediment left when they exit or expire.
     */
    struct TerrainErosionPatch {
        std::span<core::f32> mHeights{};
        std::span<const core::f32> mMask{};
        core::u32 mWidth{};
        core::u32 mHeight{};
        core::float2 mSpacing{ 1.0f };
        core::float2 mOrigin{};
    };

    auto SanitizeThermalErosion( ThermalErosionSettings &settings ) -> void;
    auto SanitizeHydraulicErosion( HydraulicErosionSettings &settings ) -> void;
    MKT_NODISCARD auto ApplyThermalErosion( const TerrainErosionPatch &patch,
        ThermalErosionSettings settings, core::f32 strength = 1.0f ) -> bool;
    MKT_NODISCARD auto ApplyHydraulicErosion( const TerrainErosionPatch &patch,
        HydraulicErosionSettings settings, core::f32 strength = 1.0f ) -> bool;

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_TERRAIN_EROSION_HH
