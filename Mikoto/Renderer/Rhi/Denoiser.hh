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

#ifndef MIKOTO_RENDERER_RHI_DENOISER_HH
#define MIKOTO_RENDERER_RHI_DENOISER_HH

#include <EASTL/array.h>

#include <Renderer/Rhi/DeviceObject.hh>

namespace mikoto::renderer::rhi {
    class ITexture;

    /** The denoisers that work on whole pictures. */
    enum class ImageDenoiserType {
        eOidn,
        eDlssRayReconstruction,
        eDlssAntiAliasing, /**< no denoiser: smooths the edges of a clean picture, in its own size */
    };

    /** How long a denoiser may take. */
    enum class ImageDenoiserQuality {
        eFast,
        eBalanced,
        eHigh,
    };

    /** Only functional RR presets exposed by the pinned NGX SDK. */
    enum class RayReconstructionPreset : core::u32 {
        eDefault = 0,
        eD = 4,
        eE = 5,
        eF = 6,
    };

    /** Whether this system can run a denoiser. */
    enum class DenoiserSupport {
        ePreparing,
        eAvailable,
        eUnavailable,
    };

    /** The render resolutions a denoiser accepts for an output size. */
    struct DenoiserInputSizes {
        core::uint2 mOptimal{};
        core::uint2 mMinimum{};
        core::uint2 mMaximum{};
        DenoiserSupport mSupport{ DenoiserSupport::eUnavailable };
    };

    /** How a dispatch went. */
    enum class DenoiserResult {
        eSuccess,
        eBusy,
        eUnavailable,
        eFailed,
    };

    /** Which denoiser to make, and for which sizes. */
    struct DenoiserDescription {
        ImageDenoiserType mType{ ImageDenoiserType::eOidn };
        ImageDenoiserQuality mQuality{ ImageDenoiserQuality::eHigh };
        RayReconstructionPreset mPreset{ RayReconstructionPreset::eDefault };
        core::uint2 mInputSize{};
        core::uint2 mOutputSize{};
        bool mHasGuides{}; /**< OIDN: every dispatch brings albedo and normals */
    };

    /**
     * Matrices are row-major. Motion is in input pixels, depth in meters along the view axis ( for
     * anti-aliasing: what the depth buffer holds ), and normal/roughness contains world-space XYZ plus
     * perceptual roughness. The jitter is where in its pixel a sample lies, from the pixel's middle.
     */
    struct DenoiserFrameParameters {
        eastl::array<float, 16> mWorldToView{};
        eastl::array<float, 16> mViewToClip{};
        core::float2 mJitter{};
        float mFrameTimeMilliseconds{ 1000.0f / 60.0f };
        /** What the colour is multiplied by before tone mapping, so the denoiser sees it as bright as the player does. */
        float mExposure{ 1.0f };
        bool mReset{};
    };

    /**
     * Images must be in unordered-access layout. Inputs are read-only storage
     * images; the caller owns barriers between initialization and evaluations.
     */
    struct DenoiserDispatch {
        /** Noisy colour. */
        ITexture *mColor{};

        // Guides. Anti-aliasing takes depth, motion and the exposure alone.
        ITexture *mDiffuseAlbedo{};
        ITexture *mSpecularAlbedo{};
        ITexture *mNormalRoughness{};
        ITexture *mDepth{};
        ITexture *mMotion{};
        ITexture *mSpecularHitDistance{};
        ITexture *mExposure{}; /**< one pixel, in place of DenoiserFrameParameters::mExposure */

        ITexture *mOutput{};
        DenoiserFrameParameters mFrame{};
    };

    /**
     * Owns one view's SDK feature, weights, scratch buffers and temporal history.
     * CreateDenoiser runs on a graph compilation worker and submits no GPU work.
     * Unsupported implementations remain valid resources and report IsReady=false.
     */
    class DenoiserBase : public DeviceObject {
    public:
        explicit DenoiserBase( const DenoiserDescription &description );

        using DeviceObject::Initialize;

        MKT_NODISCARD auto IsReady() const -> bool;
        MKT_NODISCARD auto GetError() const -> const eastl::string &;
        MKT_NODISCARD auto GetDescription() const -> const DenoiserDescription &;

    protected:
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    protected:
        DenoiserDescription mDescription{};
        eastl::string mError{};
        bool mReady{};
    };

    using DenoiserHandle = core::Ref<DenoiserBase>;
}

#endif// MIKOTO_RENDERER_RHI_DENOISER_HH
