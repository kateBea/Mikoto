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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_SPECTRUM_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_SPECTRUM_MODULE_HH

#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::renderer {

    /**
     * The RGB-to-spectrum table of spectral path tracing; mirrors pbrt/Spectrum.slang. One table of
     * resolution^3 cells per largest colour component, three sigmoid coefficients per cell, then
     * the CIE rows ( x_bar, y_bar, z_bar, D65 ) at 5 nm.
     */
    inline constexpr core::u32 kRgbToSpectrumResolution{ 64 };
    inline constexpr core::u32 kRgbToSpectrumTables{ 3 };
    inline constexpr core::u32 kSigmoidCoefficientCount{ 3 };
    inline constexpr core::u32 kCieTableSamples{ 95 };
    inline constexpr core::u32 kCieRowFloats{ 4 };
    inline constexpr core::usize kRgbToSpectrumTableBytes{
        ( static_cast<core::usize>( kRgbToSpectrumTables ) * kRgbToSpectrumResolution * kRgbToSpectrumResolution * kRgbToSpectrumResolution *
                kSigmoidCoefficientCount +
            static_cast<core::usize>( kCieTableSamples ) * kCieRowFloats ) *
        sizeof( core::f32 )
    };

    /** The table that turns colors into spectra, in the graph. */
    struct SpectrumModuleInfo {
        FGBufferHandle mTable{};
        FGPipelineHandle mPipeline{};
    };

    /** Prepares rendering with wavelengths. */
    class SpectrumModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Lookup tables" };

        /**
         * Builds the table once per graph on the GPU ( RgbToSpectrumTable_Comp, PBRT 4.6.6 ); it
         * depends on nothing the scene or the settings change.
         */
        auto RegisterPasses( FrameGraph &graph ) -> void;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_SPECTRUM_MODULE_HH
