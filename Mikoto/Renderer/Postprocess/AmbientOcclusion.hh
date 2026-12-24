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

#ifndef MIKOTO_RENDERER_POSTPROCESS_AMBIENT_OCCLUSION_HH
#define MIKOTO_RENDERER_POSTPROCESS_AMBIENT_OCCLUSION_HH

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Renderer/Postprocess/Gtao.hh>

namespace mikoto::renderer {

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

    /** Which method darkens corners, and its settings. */
    struct AmbientOcclusionSettings {
        AmbientOcclusionMethod mMethod{ AmbientOcclusionMethod::eCortao };
        SsaoSettings mSsao{};
        CortaoSettings mCortao{};
        GtaoSettings mGtao{};

        /** Strength of the method in use; zero when none is. */
        MKT_NODISCARD auto GetIntensity() const -> core::f32 {
            switch ( mMethod ) {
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

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_POSTPROCESS_AMBIENT_OCCLUSION_HH
