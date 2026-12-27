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

#ifndef MIKOTO_RENDERER_RHI_DLSS_SDK_HH
#define MIKOTO_RENDERER_RHI_DLSS_SDK_HH

// What the graphics APIs' parts of DLSS share, for the files that include NVIDIA's SDK.

#include <mutex>

#include <Renderer/Rhi/Dlss.hh>
#include <Renderer/Rhi/Denoiser.hh>

#if MIKOTO_ENABLE_DLSS
#include <Platform/Windows/Windows.hh>

#include <nvsdk_ngx.h>
#include <nvsdk_ngx_defs.h>
#include <nvsdk_ngx_defs_dlssd.h>
#include <nvsdk_ngx_params.h>
#include <nvsdk_ngx_params_dlssd.h>

namespace mikoto::renderer::rhi {

    inline constexpr const char *kDlssProjectId{ "9b1d438f-6325-4a6c-bb57-ef08283f3ae1" };
    inline constexpr const char *kDlssEngineVersion{ "1.0" };
    inline constexpr core::u32 kDlssGpuNodeMask{ 1 };
    inline constexpr core::u32 kNvidiaVendorId{ 0x10de };

    /** NGX has one state for the whole program: discovery, start, creation, evaluation and end take turns. */
    MKT_NODISCARD auto GetDlssMutex() -> std::mutex &;

    /** What NGX is asked about a feature with. @p common has to outlive it. */
    MKT_NODISCARD auto GetDlssDiscoveryInfo( DlssKind kind, const NVSDK_NGX_FeatureCommonInfo &common ) -> NVSDK_NGX_FeatureDiscoveryInfo;

    MKT_NODISCARD auto GetRayReconstructionCreation( const DlssFeatureDescription &description ) -> NVSDK_NGX_DLSSD_Create_Params;
    MKT_NODISCARD auto GetAntiAliasingCreation( const DlssFeatureDescription &description ) -> NVSDK_NGX_DLSS_Create_Params;

    /** Fills in what an evaluation says without a texture, alike for both graphics APIs. */
    template<typename Parameters>
    auto SetDlssFrame( Parameters &parameters, const DenoiserFrameParameters &frame, const DlssFeatureDescription &description ) -> void {
        // NGX wants the way back to the pixel's middle; Mikoto says where the picture lies on the film.
        parameters.InJitterOffsetX = -frame.mJitter.x;
        parameters.InJitterOffsetY = -frame.mJitter.y;
        parameters.InMVScaleX = 1.0f;
        parameters.InMVScaleY = 1.0f;
        parameters.InRenderSubrectDimensions.Width = description.mInputSize.x;
        parameters.InRenderSubrectDimensions.Height = description.mInputSize.y;
        parameters.InReset = frame.mReset ? 1 : 0;
        parameters.InPreExposure = 1.0f;
        parameters.InExposureScale = frame.mExposure;
        parameters.InFrameTimeDeltaInMsec = frame.mFrameTimeMilliseconds;
    }
}
#endif

#endif// MIKOTO_RENDERER_RHI_DLSS_SDK_HH
