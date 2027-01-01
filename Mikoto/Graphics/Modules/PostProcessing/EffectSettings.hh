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

#ifndef MIKOTO_GRAPHICS_EFFECT_SETTINGS_HH
#define MIKOTO_GRAPHICS_EFFECT_SETTINGS_HH

#include <cmath>

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/PostProcessSettings.hh>

namespace mikoto::graphics {

    // =================================================
    // GTAO
    // =================================================

    /**
     * XeGTAO's tuned defaults; radius is in view/world units, not pixels.
     * https://github.com/GameTechDev/XeGTAO/blob/a5b1686c7ea37788eeb3576b5be47f7c03db532c/Source/Rendering/Shaders/XeGTAO.h
     */
    struct GtaoSettings {
        static constexpr core::u32 kMaxSlices{ 8 };
        static constexpr core::u32 kMaxStepsPerSlice{ 8 };
        static constexpr core::u32 kMaxDenoisePasses{ 3 };

        // Quality.
        core::u32 mSlices{ 3 };
        core::u32 mStepsPerSlice{ 3 };
        core::u32 mDenoisePasses{ 1 };

        core::f32 mRadius{ 0.5f };
        core::f32 mIntensity{ 1.0f };

        // Tuning, with the defaults of Intel's XeGTAO.
        core::f32 mRadiusMultiplier{ 1.457f };
        core::f32 mFalloffRange{ 0.615f };
        core::f32 mSampleDistributionPower{ 2.0f };
        core::f32 mThinOccluderCompensation{};
        core::f32 mFinalValuePower{ 2.2f };
        core::f32 mDepthMipOffset{ 3.3f };

        core::f32 mDenoiseStrength{ 1.0f };

        auto operator==( const GtaoSettings &other ) const -> bool = default;
    };

    // =================================================
    // Ambient occlusion
    // =================================================

    inline constexpr core::f32 kMaxAmbientOcclusionIntensity{ 4.0f };

    /** Hemisphere-kernel SSAO ( Crytek 2007, Chapman 2013 ): SSAO_Comp.slang and SSAOBlur_Comp.slang. */
    struct SsaoSettings {
        // Limits the settings are kept within.
        static constexpr core::u32 kMinSamples{ 4 };
        static constexpr core::u32 kMaxSamples{ 64 };
        static constexpr core::f32 kMinRadius{ 0.01f };
        static constexpr core::f32 kMaxRadius{ 10.0f };
        static constexpr core::f32 kMaxBias{ 0.5f };
        static constexpr core::u32 kMaxBlurRadius{ 4 };
        static constexpr core::f32 kMinBlurDepthSigma{ 0.01f };
        static constexpr core::f32 kMaxBlurDepthSigma{ 1.0f };

        core::f32 mIntensity{ 1.0f };
        core::u32 mSamples{ 32 };
        core::f32 mRadius{ 0.5f }; /**< View-space meters. */
        core::f32 mBias{ 0.025f };
        core::u32 mBlurRadius{ 2 }; /**< Pixels on each side; 0 disables the blur. */
        core::f32 mBlurDepthSigma{ 0.1f };

        auto operator==( const SsaoSettings &other ) const -> bool = default;
    };

    /**
     * CORTAO ( Circular Occluder Ray-Traced AO ). The shader receives these through its own
     * parameter block, built in PostProcessModule.cc. Defaults are the upstream recommendations
     * ( vendor/CORTAO in the shader folder ).
     */
    struct CortaoSettings {
        // Limits the settings are kept within.
        static constexpr core::f32 kMinScreenRadius{ 0.02f };
        static constexpr core::f32 kMaxScreenRadius{ 1.0f };
        static constexpr core::f32 kMinMipBias{ -8.0f };
        static constexpr core::f32 kMaxMipBias{ 2.0f };
        static constexpr core::f32 kMinSlopeCompensation{ 1.0f };
        static constexpr core::f32 kMaxSlopeCompensation{ 16.0f };
        static constexpr core::f32 kMinBackfaceThreshold{ -1.0f };
        static constexpr core::f32 kMaxBackfaceThreshold{ 1.0f };
        static constexpr core::f32 kMaxBackfaceBoost{ 1.0f };
        static constexpr core::f32 kMinFilterDepthSensitivity{ 1.0f };
        static constexpr core::f32 kMaxFilterDepthSensitivity{ 4096.0f };
        static constexpr core::f32 kMinFilterNormalSensitivity{ 1.0f };
        static constexpr core::f32 kMaxFilterNormalSensitivity{ 256.0f };

        core::f32 mIntensity{ 1.0f };
        core::f32 mMaxScreenRadius{ 0.2f }; /**< Fraction of the screen a sample disc may span. */

        // Tracing.
        core::f32 mMipBias{ -4.0f };
        core::f32 mMaxSlopeCompensation{ 4.0f };
        core::f32 mBackfaceThreshold{ 0.5f };
        core::f32 mBackfaceBoost{ 0.0f };

        // Filter.
        core::f32 mFilterDepthSensitivity{ 512.0f };
        core::f32 mFilterNormalSensitivity{ 16.0f };

        auto operator==( const CortaoSettings &other ) const -> bool = default;
    };

    /**
     * Screen-space ambient occlusion: one method at a time feeds the lighting passes.
     * Ray-traced AO, when enabled, replaces whichever method is chosen here.
     */
    enum class AmbientOcclusionMethod : core::u8 {
        eNone,
        eCortao,
        eGtao,
        eSsao,
    };

    inline constexpr core::u32 kAmbientOcclusionMethodCount{ 4 };

    /** The settings of each method that darkens corners. */
    struct AmbientOcclusionSettings {
        SsaoSettings mSsao{};
        CortaoSettings mCortao{};
        GtaoSettings mGtao{};

        /** Strength of a method; zero for none. */
        MKT_NODISCARD auto GetIntensity( const AmbientOcclusionMethod method ) const -> core::f32 {
            switch ( method ) {
                case AmbientOcclusionMethod::eSsao: {
                    return mSsao.mIntensity;
                }
                case AmbientOcclusionMethod::eCortao: {
                    return mCortao.mIntensity;
                }
                case AmbientOcclusionMethod::eGtao: {
                    return mGtao.mIntensity;
                }
                case AmbientOcclusionMethod::eNone: {
                    break;
                }
            }

            return 0.0f;
        }

        auto operator==( const AmbientOcclusionSettings &other ) const -> bool = default;
    };

    // =================================================
    // Anti-aliasing
    // =================================================

    /** How jagged edges are smoothed. Saved by number: new ones go at the end. */
    enum class AntiAliasing : core::u32 {
        eNone,
        eMsaa,     /**< several samples on the edges of meshes: sharp, nothing trails */
        eTemporal, /**< each picture blended with the last ones ( TemporalModule ): everything on screen */
        eDlaa,     /**< the same by NVIDIA's network, on RTX cards; TAA elsewhere */
        eSmaa,     /**< from one picture, by the shape of its edges ( SmaaModule ): cheap, on every card */
        eCount,
    };

    /** How much temporal anti-aliasing spends. */
    enum class TemporalQuality : core::u32 {
        eMedium, /**< the plain blend, a little soft in motion */
        eHigh,   /**< sharpened, and textures read half a level finer */
        eUltra,  /**< the last pictures kept at twice the size: least blur in motion, about four times the work */
        eCount,
    };

    /** Temporal anti-aliasing. */
    struct TemporalAntiAliasingSettings {
        TemporalQuality mQuality{ TemporalQuality::eHigh };

        /** Brings back contrast the blend takes, from 0 to 1. Not used at medium quality. */
        core::f32 mSharpness{ 0.5f };

        MKT_NODISCARD auto operator==( const TemporalAntiAliasingSettings & ) const -> bool = default;
    };

    // =================================================
    // Bloom
    // =================================================

    /** Where the light around bright things comes from. */
    enum class BloomMethod : core::u32 {
        eLens, /**< Every pixel gives a small part of its light to its surroundings, as in a lens. */
        eGlow, /**< Light is added around what is brighter than a threshold. A style. */
        eCount,
    };

    /** How the light spreads around bright things. */
    struct BloomLook {
        BloomMethod mMethod{ BloomMethod::eLens };

        core::f32 mSpread{ 0.04f }; /**< Lens: the part of its light that a pixel gives away. */

        core::f32 mThreshold{}; /**< Glow: stops over white in the exposed picture. */
        core::f32 mIntensity{ 0.25f };

        core::f32 mScatter{ 0.85f };
        core::f32 mRadius{ 1.0f };
    };

    /** A look, and whether there is bloom at all. */
    struct BloomSettings : BloomLook {
        bool mEnabled{ true };
    };

    /** How much of the spread light the picture gets; zero without bloom. */
    MKT_NODISCARD constexpr auto GetBloomStrength( const BloomSettings &settings ) -> core::f32 {
        if ( !settings.mEnabled ) {
            return 0.0f;
        }

        return settings.mMethod == BloomMethod::eLens ? settings.mSpread : settings.mIntensity;
    }

    /** What the picture keeps of its own light: a lens only moves it. */
    MKT_NODISCARD constexpr auto GetBloomRemainder( const BloomSettings &settings ) -> core::f32 {
        return settings.mMethod == BloomMethod::eLens ? 1.0f - GetBloomStrength( settings ) : 1.0f;
    }

    /** The light a pixel needs before it glows, in the renderer's units, under this exposure. */
    MKT_NODISCARD inline auto GetBloomThreshold( const BloomLook &settings, const core::f32 exposure ) -> core::f32 {
        return settings.mMethod == BloomMethod::eLens ? 0.0f : std::exp2( settings.mThreshold ) / exposure;
    }

    /** Brighter light than this many times white spreads as if it were this bright: the sun must not cover the picture. */
    inline constexpr core::f32 kBrightestBloom{ 64.0f };

    // =================================================
    // Chromatic aberration
    // =================================================

    /**
     * Lateral chromatic aberration ( ChromaticAberration_Helpers.slang ): each wavelength's image is
     * scaled about the frame's centre by its own magnification, so edges fringe into a rainbow that
     * grows towards the corners. Applied to HDR colour before tone mapping.
     */
    struct ChromaticAberrationSettings {
        /**
         * The fringe's width at a corner, in percent of the half-diagonal ( about 11 px at 1080p for
         * 1 % ). Past 3 % the 16 wavelength samples start to separate.
         */
        static constexpr core::f32 kMaxIntensity{ 3.0f };
        static constexpr core::f32 kDefaultIntensity{ 0.5f };
        /** Field height where the fringe starts: 0 the centre, 1 a corner. */
        static constexpr core::f32 kMaxStartOffset{ 0.95f };

        bool mEnabled{};
        core::f32 mIntensity{ kDefaultIntensity };
        core::f32 mStartOffset{};

        MKT_NODISCARD auto IsActive() const -> bool {
            return mEnabled && mIntensity > 0.0f;
        }

        MKT_NODISCARD auto Clamped() const -> ChromaticAberrationSettings {
            return ChromaticAberrationSettings{
                .mEnabled = mEnabled,
                .mIntensity = eastl::clamp( mIntensity, 0.0f, kMaxIntensity ),
                .mStartOffset = eastl::clamp( mStartOffset, 0.0f, kMaxStartOffset ),
            };
        }
    };

    // =================================================
    // Lens distortion
    // =================================================

    /** Sampling parameters mirrored by LensDistortion_Helpers.slang. */
    struct LensDistortionParameters {
        core::float4 mCoefficients{}; /**< Artistic kx/ky/unused, or calibrated k1/k2/k3; w enables. */
        core::float4 mTangentialCenter{ 0.0f, 0.0f, 0.5f, 0.5f }; /**< p1/p2, UV center. */
        core::float4 mScale{ 1.0f, 1.0f, 1.0f, 0.0f }; /**< Radius metric or focal scale, zoom, calibration flag. */
    };

    /** Prepares aspect-correct artistic mapping/crop or the authored calibration.
     * aspectRatio is the sampled image width / height. No GPU work or allocations.
     */
    MKT_NODISCARD auto GetLensDistortionParameters( const material::LensDistortionSettings &settings,
        core::f32 aspectRatio ) -> LensDistortionParameters;

    // =================================================
    // Motion blur
    // =================================================

    inline constexpr core::f32 kFullShutterAngle{ 360.0f };

    /** Motion blur of raster views; the path tracer has a real shutter. */
    struct MotionBlurSettings {
        bool mEnabled{};

        /** In degrees: how much of a frame the shutter stays open. 180, half of it, is what films use. */
        core::f32 mShutterAngle{ 180.0f };

        MKT_NODISCARD auto operator==( const MotionBlurSettings & ) const -> bool = default;
    };

    // =================================================
    // The grid
    // =================================================

    /** Where the viewport's grid lies. */
    enum class InfiniteGridPlane : core::u8 {
        eGround, /**< X and Z */
        eFront,  /**< X and Y, for flat games */
    };

    /** How the viewport's grid looks. */
    struct InfiniteGridSettings {
        core::f32 mCellSize{ 1.0f };
        core::f32 mOpacity{ 1.0f };
        core::f32 mLineWidth{ 1.0f };
        core::f32 mAxisWidth{ 1.5f };

        bool mShowXAxis{ true };
        bool mShowYAxis{};
        bool mShowZAxis{ true };

        auto operator==( const InfiniteGridSettings & ) const -> bool = default;
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_EFFECT_SETTINGS_HH
