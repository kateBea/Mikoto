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

#ifndef MIKOTO_GRAPHICS_VIEW_FRAME_HH
#define MIKOTO_GRAPHICS_VIEW_FRAME_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Graphics/Core/SceneRenderer.hh>
#include <Graphics/Modules/Atmosphere/AirModule.hh>
#include <Graphics/Modules/Atmosphere/CloudsModule.hh>
#include <Graphics/Modules/Lighting/IndirectLightingModule.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/Overlays/DebugModule.hh>
#include <Graphics/Modules/Overlays/SelectionModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/PostProcessModule.hh>
#include <Graphics/Modules/PostProcessing/PresentationModule.hh>
#include <Graphics/Modules/PostProcessing/TemporalModule.hh>
#include <Graphics/Modules/PostProcessing/TonemapModule.hh>
#include <Graphics/Modules/RayTracing/Denoiser.hh>
#include <Graphics/Modules/RayTracing/RayTracing.hh>
#include <Graphics/Modules/RayTracing/RayTracingModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>
#include <Graphics/Modules/Surfaces/TransparencyModule.hh>
#include <Graphics/Modules/Surfaces/UserShaderModule.hh>

#include <Rhi/Types.hh>

#include <Scene/Camera.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    /**
     * Everything the shape of a view's frame graph depends on: graph settings and what the
     * scene needs. A view whose key changes builds a new graph in the background.
     */
    struct RenderGraphKey {
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        /** Path tracer and denoiser input size; DLSS can make it smaller than the output. */
        core::uint2 mTraceDimensions{};
        rhi::Multisampling mMultisampling{ rhi::Multisampling::eMsaaX1 };

        bool mTemporal{}; /**< pictures are averaged over time ( TemporalModule ), by us or by NVIDIA's network */
        TemporalQuality mTemporalQuality{};
        bool mDlaa{};
        bool mSmaa{};
        bool mMotionBlur{};

        ShadowMapQuality mShadowQuality{ ShadowMapQuality::eMedium };
        bool mCascadedShadows{ true };
        ShadowMethod mShadowMethod{};
        bool mSunRays{}; /**< the suns' shadows are traced ( SunShadowModule ) */

        // Rays.
        bool mRayTracingPipelines{};  /**< the device can trace them */
        bool mTracesRays{};           /**< raster lighting does ( RayTracingModule ) */
        bool mTracedOcclusion{};      /**< ambient occlusion is traced, for the picture or to be looked at */
        core::u32 mPathFeatures{};    /**< kPathFeature* the shaders that trace are compiled with */

        /** Ray-traced indirect light covers a quarter of the pixels ( raster views ). */
        bool mHalfResolutionIndirect{};

        // Path tracing.
        bool mPathTracing{};
        bool mRayQueryCompute{}; /**< the trace pass runs as compute with inline ray queries */
        bool mOpenPbrOracle{};  /**< the path tracer shades with Adobe's openpbr-bsdf */
        bool mPathAovs{};       /**< the path tracer accumulates reference AOVs */
        bool mAdaptiveSampling{}; /**< the path tracer keeps per-pixel statistics */
        bool mRestirDirect{};    /**< ReSTIR DI resamples the first surface's direct light ( denoised views, ray queries ) */
        bool mRestirIndirect{};  /**< ReSTIR GI resamples its first bounce ( denoised views, ray queries ) */
        bool mRestirPaths{};     /**< ReSTIR PT resamples whole paths after it ( denoised views, ray queries ) */
        IndirectLighting mIndirectLighting{}; /**< what the volume of light around a view holds ( AmbientLightModule ) */
        bool mProbeBake{}; /**< a bake of probe volumes runs ( ProbeVolumeWorld ) */
        bool mRadianceCache{};   /**< paths end in a world-space cache of bounced light ( ray queries ) */
        bool mPathGuiding{};     /**< reference paths learn and use a guide ( PathGuiding_Comp ) */

        DisplayEncoding mDisplayEncoding{}; /**< the tone-mapped target's format follows it */
        bool mFullFloatLight{}; /**< light is kept in whole floats until tone mapping ( GeomShadingModuleInfo::mLightFormat ) */

        // Raster.
        bool mOcclusionCulling{ true };
        bool mVirtualGeometry{}; /**< meshes that have clusters are drawn from them ( VirtualCulling ) */
        bool mPlantClusters{};   /**< those that sway in the wind, too */
        bool mComputeClusters{}; /**< a compute shader draws the small ones */
        bool mMaskClusters{};    /**< outlines are drawn from clusters, since the picture shows them */
        ShadingPath mShadingPath{ ShadingPath::eDeferred };
        bool mDepthOfField{ true }; /**< any quality but Off: the levels share their passes */
        AmbientOcclusionMethod mAmbientOcclusion{};
        core::u32 mGtaoDenoisePasses{};

        bool mScreenSpaceReflections{};
        bool mScreenSpaceReflectionsHalfResolution{};

        // Clouds.
        CloudTraceResolution mCloudsTraceResolution{};
        core::u32 mCloudFieldResolution{};
        core::u32 mCloudShadowMapResolution{};

        /** Denoiser fields that change its passes; unused fields keep their defaults. */
        bool mDenoiser{};

        DenoiserBackend mDenoiserBackend{};
        DenoiserComparison mDenoiserComparison{};
        bool mDenoiserHandOff{}; /**< still views change over to OIDN */
        bool mLightChange{};     /**< finds where light changed, for denoisers with a memory ( ray queries ) */
        bool mShowsGuides{};     /**< the noisy picture or a guide is shown */
        DenoiserType mNrdType{};
        OidnQuality mOidnQuality{};

        // DLSS ray reconstruction.
        DlssInputResolution mDlssInputResolution{};
        rhi::RayReconstructionPreset mDlssPreset{};

        // Views and overlays.
        SceneRendererFlags mFlags{};
        MeshletDebugMode mMeshletView{};
        bool mSceneRadianceOutput{}; /**< capture views: the final image is HDR radiance */
        bool mOverlays{}; /**< the text panels' passes ( OverlayModule ) */

        // Scene requirements.
        bool mEnvironment{};
        bool mSubsurface{};
        bool mBehindHair{};

        bool mFog{};
        bool mSmoke{};
        bool mWeather{};
        FogQuality mFogQuality{ FogQuality::eMedium };
        bool mGlassBehindAir{}; /**< with MSAA and haze or fog: glass is drawn after them, over every sample again */
        core::u32 mCloudVolumes{};
        bool mCloudLighting{}; /**< Cloud light caches and shadow maps ( SceneRequirements ). */

        core::u32 mWaterRefractionPlanes{};

        bool mTerrainVirtualTexture{}; /**< A landscape bakes its layers ( raster views only ). */

        bool mGameUiLayers{}; /**< Images for UI layers and filters, once a document is open ( GameUiModule ). */

        /** Order-independent transparency: on only without MSAA, in raster views. */
        TransparencyLayout mTransparency{};

        /** Compiled materials changed the shaders. */
        core::u64 mShaderRevision{};

        /** The project's own shaders ( UserShaderModule ). */
        UserShaderRequirements mUserShaders{};

        /** Whether the graph has the large shaders that trace: building them can take minutes. */
        MKT_NODISCARD auto UsesRays() const -> bool { return mPathTracing || mTracesRays; }

        MKT_NODISCARD auto operator==( const RenderGraphKey & ) const -> bool = default;
    };

    /** The size of the picture the denoiser gets: indirect light alone over raster shading, else what is traced. */
    MKT_NODISCARD auto GetDenoiserInputSize( const RenderGraphKey &key ) -> core::uint2;

    /** What the scene needs from the graph, worked out each frame. */
    struct SceneRequirements {
        bool mEnvironment{};
        bool mSubsurface{};
        bool mBehindHair{}; // drawn characters whose brows or eyes show through their hair

        // Volumes.
        bool mFog{};
        bool mWeather{};
        bool mSmoke{};
        bool mHaze{};
        core::u32 mCloudVolumes{};
        bool mCloudLighting{};// Light caches and shadow maps: raster views, or grass under path tracing.

        core::u32 mWaterRefractionPlanes{};
        bool mTerrainVirtualTexture{};
        bool mProbeBake{}; // a probe volume is being baked

        bool mDarkView{}; // darker than half floats have steps for
        bool mGameUiLayers{};
        UserShaderRequirements mUserShaders{};
        core::u32 mPathFeatures{}; // kPathFeature*, as far as the scene tells before it is traced
    };

    /** Everything about one frame of a view, worked out once. Modules only read it, in Prepare. */
    struct ViewFrame {
        core::u64 mIndex{}; /**< RenderSystem::GetFrameIndex: the same for every view of a frame */

        const scene::World *mWorld{};
        const scene::SceneCamera *mCamera{};

        const RenderGraphKey &mKey;
        const SceneRenderSettings &mSettings;
        const ViewInputs &mInputs;

        SceneEnvironment mEnvironment{};

        // The picture.
        scene::CameraLook mLook{};
        SceneBackgroundType mBackground{};
        FinalImageType mFinalImage{}; /**< of those that the graph in use has */

        /** By what light is multiplied before tone mapping: what was measured, a few frames late, where the camera adapts. */
        core::f32 mExposure{};
        core::f32 mCameraExposure{}; /**< by its settings alone */
        core::f32 mFocusDistance{};

        // Levels of detail, and meshes at all: armatures can be looked at without them.
        core::f32 mLodError{};
        ArmatureDebugMode mArmatureMode{};
        bool mShowsMeshes{ true };

        // Rays, with everything decided that depends on the device and on what is traced.
        RayTracingSetup mRayTracing{};
        DenoiserSettings mDenoiser{};
        bool mRaysMeetClusters{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_VIEW_FRAME_HH
