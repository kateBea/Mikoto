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

#ifndef MIKOTO_GRAPHICS_TONEMAP_MODULE_HH
#define MIKOTO_GRAPHICS_TONEMAP_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Modules/PostProcessing/EffectSettings.hh>

namespace mikoto::graphics {

    struct ViewFrame;

    // =================================================
    // The curve of the picture
    // =================================================

    /** Output transforms ( Tonemap_Helpers.slang ); saved scenes store the number, so new ones go last. */
    enum class ToneMapper : core::i32 {
        eAces, /**< ACES 2.0, baked into LUTs by OpenColorIO ( ToneMapping/Aces2Luts.bin ) */
        eLinear,
        eReinhard,
        eUncharted2,
        eKhronos_Neutral,
        eAgX, /**< Blender's default view; the default for new scenes */
        eGranTurismo, /**< Gran Turismo 7's ( Tonemap_GranTurismo.slang ). */
        eCount,
    };

    /** How the tone-mapped image is encoded for the display. */
    enum class DisplayEncoding : core::u32 {
        eSrgb, /**< SDR: the sRGB transfer function */
        ePq,  /**< HDR10: PQ in Rec.2020 on an HDR swapchain */
    };

    /** What the tone mapping shows instead of the image ( Tonemap_Frag.slang ). */
    enum class LuminanceView : core::u32 {
        eOff,
        eLuminance,
        eLightness,
        eDifference,
        eExposure, /**< A color per stop around middle grey ( GetExposureColor ). */
    };

    /** ITU-R BT.2408's HDR reference white and a common HDR10 mastering peak. */
    inline constexpr core::f32 kDefaultPaperWhiteNits{ 203.0f };
    inline constexpr core::f32 kDefaultPeakNits{ 1000.0f };

    /** How colors are encoded for the screen, in standard or high dynamic range. */
    struct DisplayOutputSettings {
        DisplayEncoding mEncoding{ DisplayEncoding::eSrgb };
        core::f32 mPaperWhite{ kDefaultPaperWhiteNits }; /**< nits of display-referred white in HDR10 */
        core::f32 mPeak{ kDefaultPeakNits };            /**< the display's peak luminance, nits */

        MKT_NODISCARD auto operator==( const DisplayOutputSettings & ) const -> bool = default;
    };

    /** ACES 2.0's output transforms baked by OpenColorIO; see LoadToneMapLuts. */
    struct ToneMapLuts {
        core::u32 mSize{}; /**< entries per axis */
        core::f32 mLogMin{}; /**< the log2 shaper's range of exposed scene-linear values */
        core::f32 mLogMax{};
        eastl::vector<core::f32> mValues{}; /**< mSize³ RGB per LUT: SDR ( sRGB ), then HDR ( PQ ) */
    };

    inline constexpr core::u32 kToneMapLutCount{ 2 };
    inline constexpr core::cstr kToneMapLutsPath{ "Resources/ToneMapping/Aces2Luts.bin" };

    /** Reads Aces2Luts.bin ( its README gives the format ). @throws RuntimeException when missing or malformed. */
    MKT_NODISCARD auto LoadToneMapLuts( const filesystem::Path &path = filesystem::Path{ kToneMapLutsPath } ) -> ToneMapLuts;

    /** Turns the scene's light into colors a screen can show. */
    class TonemapModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Post processing" };

        explicit TonemapModule( rhi::RenderResolution resolution );

        auto RegisterColorGradientPass( FrameGraph& graph ) -> void;
        /** The display output's encoding decides the target's format, so it is fixed per graph. */
        auto RegisterTonemapPass( FrameGraph& graph, DisplayEncoding encoding = DisplayEncoding::eSrgb ) -> void;

        auto Prepare( const ViewFrame &frame ) -> void;
    private:
        // [Internal usage]
        auto RegisterLuts( FrameGraph &graph ) -> void;

    private:
        ToneMapper mToneMapType{ ToneMapper::eAgX };
        core::f32 mExposure{ 1.0f };

        LuminanceView mLuminanceView{};

        // Output.
        DisplayOutputSettings mDisplay{};
        DisplayEncoding mEncoding{ DisplayEncoding::eSrgb };

        ChromaticAberrationSettings mChromaticAberration{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        // ACES 2.0's LUTs; empty when the file is missing, and ACES then falls back to AgX.
        eastl::array<FGTextureHandle, kToneMapLutCount> mLuts{};

        FGBufferHandle mLutSource{};
        FGSamplerHandle mLutSampler{};
        FGPipelineHandle mLutPipeline{};

        core::u32 mLutSize{};
        core::f32 mLutLogMin{};
        core::f32 mLutLogMax{};
    };

    // =================================================
    // Exposure by place
    // =================================================

    /** The grid that the tone mapping looks a pixel's surroundings up in. */
    struct LocalExposureModuleInfo {
        FGBufferHandle mCells{};
        FGTextureHandle mGrid{};
        FGTextureHandle mScratch{};
        FGSamplerHandle mSampler{};

        core::float2 mTiles{}; /**< The picture's size in tiles of the grid, with their fractions. */
    };

    /**
     * Finds how bright the surroundings of every pixel are, for ExposureSettings::mLocalShadows and
     * mLocalHighlights ( base/LocalExposure.slang ). The tone mapping uses it. Its passes only run while one
     * of the two is on.
     */
    class LocalExposureModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Post processing" };

        /**
         * @param size The picture's, in pixels.
         * @param picture What the tone mapping reads. The view's exposure passes come first.
         */
        auto RegisterPasses( FrameGraph &graph, const core::uint2 &size, FGTextureHandle picture ) -> void;
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_TONEMAP_MODULE_HH
