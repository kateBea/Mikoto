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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_WATER_SPECTRUM_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_WATER_SPECTRUM_HH

#include <EASTL/vector.h>

#include <Core/Types.hh>
#include <Scene/Component.hh>

namespace mikoto::renderer {

    inline constexpr core::u32 kWaterSpectrumResolution{ 256 };
    inline constexpr core::f32 kWaterCascadeLengthRatio{ 16.0f };
    inline constexpr core::f32 kWaterCascadeMaximumCycles{ 64.0f };

    /** A range of wave lengths that one patch simulates. */
    struct WaterSpectrumBand {
        core::f32 mPatchLength{};
        core::f32 mMinimumWaveNumber{};
        core::f32 mMaximumWaveNumber{};

        auto operator==( const WaterSpectrumBand & ) const -> bool = default;
    };

    /** Disjoint radial frequency bands; patch length is the medium-scale domain in metres. */
    MKT_NODISCARD auto GetWaterSpectrumBand( const scene::WaterSimulationComponent::FftSettings &settings,
        core::u32 cascade ) -> WaterSpectrumBand;

    /** Deterministic h0 in natural FFT order. Only settings edits regenerate this CPU data. */
    auto GenerateWaterSpectrum( const scene::WaterSimulationComponent::FftSettings &settings,
        const WaterSpectrumBand &band, eastl::vector<core::float2> &spectrum ) -> void;

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_WATER_SPECTRUM_HH
