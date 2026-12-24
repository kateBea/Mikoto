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

#ifndef MIKOTO_RENDERER_DENOISING_DENOISER_HH
#define MIKOTO_RENDERER_DENOISING_DENOISER_HH

#include <EASTL/array.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>

namespace mikoto::renderer {
    /** The pictures a denoiser reads, as indices into the texture table. */
    struct DenoiserInputs {
        // Radiance to filter.
        FGTextureHandle mDiffuse{};
        FGTextureHandle mSpecular{};

        // Guides.
        FGTextureHandle mNormalRoughness{};
        FGTextureHandle mViewZ{};
        FGTextureHandle mMotion{};

        /** What the filtered radiance is multiplied by, and what is added to it. */
        FGTextureHandle mDiffuseFactor{};
        FGTextureHandle mSpecularFactor{};
        FGTextureHandle mBase{};

        MKT_NODISCARD auto Textures() const -> eastl::array<FGTextureHandle, 8> {
            return { mDiffuse, mSpecular, mNormalRoughness, mViewZ, mMotion, mDiffuseFactor, mSpecularFactor, mBase };
        }
    };

    /** Debug attachments are selectable viewport outputs, independently of beauty composition. */
    struct DenoiserModuleInfo {
        FGTextureHandle mValidation{};
        bool mValidationReady{};
    };

    /** What ray-tracing shaders need in order to write a denoiser's inputs. */
    struct DenoiserRayData {
        core::float4x4 mWorldToView{ 1.0f };

        // Bindless images.
        core::uint4 mImages0{};
        core::uint4 mImages1{};

        core::u64 mPreviousPositions{};

        core::u32 mEnabled{};
        core::u32 mMethod{};
        core::float4 mJitter{};
    };

    /** NRD's denoisers. */
    enum class DenoiserType : core::u32 {
        eReblur,
        eRelax
    };

    /** The denoising libraries. */
    enum class DenoiserBackend : core::u32 {
        eNrd,
        eOidn,
        eDlss
    };

    /** How long OIDN may take. */
    enum class OidnQuality : core::u32 {
        eFast,
        eBalanced,
        eHigh
    };

    /** How small the picture is before DLSS scales it up. */
    enum class DlssInputResolution : core::u32 {
        eNative,
        eOptimal,
        eMinimum,
        eMaximum,
    };

    /** Which denoiser cleans up ray tracing, and how. */
    struct DenoiserSettings {
        /**
         * Off by default: the denoiser runs every frame at full resolution and is a large share
         * of a path-traced frame. Projects that save it on keep it.
         */
        bool mEnabled{ false };

        // Backends.
        DenoiserBackend mBackend{ DenoiserBackend::eOidn };
        OidnQuality mOidnQuality{ OidnQuality::eHigh };
        DenoiserType mType{ DenoiserType::eReblur };

        // DLSS ray reconstruction.
        DlssInputResolution mDlssInputResolution{ DlssInputResolution::eNative };
        rhi::RayReconstructionPreset mDlssPreset{ rhi::RayReconstructionPreset::eDefault };
        bool mDlssClearGlass{ true };
        /**
         * DLSS RR hands a still view off to OIDN once it has gathered this many samples per pixel
         * ( vk_gltf_renderer's default is 64 ); zero keeps DLSS RR. Path tracing only.
         */
        core::u32 mHandOffSamples{};
        static constexpr core::u32 kMaxHandOffSamples{ 65536 };

        // NRD.
        core::u32 mHistoryFrames{ 30 };
        core::u32 mFastHistoryFrames{ 6 };
        core::u32 mAtrousIterations{ 5 };
        core::f32 mDisocclusionThreshold{ .01f };
        core::f32 mSplitScreen{};
        bool mAdaptiveSampling{ true };
        bool mResponsiveHistory{ true };
        bool mAntiFirefly{ true };

        // Set while running, never saved.
        bool mReconstructionGuides{}; /**< Runtime-only RR input preview; not serialized. */
        bool mValidation{}; /**< Runtime-only viewport selection; not serialized. */
        core::u32 mResetRevision{}; /**< Runtime-only reset command; not serialized. */

        auto Sanitize() -> void;
        auto operator==( const DenoiserSettings & ) const -> bool = default;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_DENOISING_DENOISER_HH
