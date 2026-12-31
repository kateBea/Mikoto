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

#ifndef MIKOTO_RENDERER_WORLD_VIEW_STATE_HH
#define MIKOTO_RENDERER_WORLD_VIEW_STATE_HH

#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/Renderer.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Core/ViewFeature.hh>
#include <Renderer/ForwardRenderer/Passes/AirModule.hh>
#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CaptureModule.hh>
#include <Renderer/ForwardRenderer/Passes/ReferenceCaptureModule.hh>
#include <Renderer/ForwardRenderer/Passes/OpenPbrTablesModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/DebugModule.hh>
#include <Renderer/ForwardRenderer/Passes/OverlayModule.hh>
#include <Renderer/ForwardRenderer/Passes/DebugOverlayModule.hh>
#include <Renderer/ForwardRenderer/Passes/DecalModule.hh>
#include <Renderer/ForwardRenderer/Passes/DenoiserModule.hh>
#include <Renderer/ForwardRenderer/Passes/DepthOfFieldModule.hh>
#include <Renderer/ForwardRenderer/Passes/FocusMeterModule.hh>
#include <Renderer/ForwardRenderer/Passes/LightMeterModule.hh>
#include <Renderer/ForwardRenderer/Passes/LocalExposureModule.hh>
#include <Renderer/ForwardRenderer/Passes/TextureRequestModule.hh>
#include <Renderer/ForwardRenderer/Passes/DisplayEffectsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/GameUiModule.hh>
#include <Renderer/ForwardRenderer/Passes/GuiModule.hh>
#include <Renderer/ForwardRenderer/Passes/HelperModule.hh>
#include <Renderer/ForwardRenderer/Passes/ImpostorModule.hh>
#include <Renderer/ForwardRenderer/Passes/IndirectLightingModule.hh>
#include <Renderer/ForwardRenderer/Passes/MaterialModule.hh>
#include <Renderer/ForwardRenderer/Passes/MousePickingModule.hh>
#include <Renderer/ForwardRenderer/Passes/OutlineModule.hh>
#include <Renderer/ForwardRenderer/Passes/PathTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/ReflectionProbeModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShaderToyModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/SunShadowModule.hh>
#include <Renderer/ForwardRenderer/Passes/SubsurfaceScatteringModule.hh>
#include <Renderer/ForwardRenderer/Passes/SurfaceModule.hh>
#include <Renderer/ForwardRenderer/Passes/GrassModule.hh>
#include <Renderer/ForwardRenderer/Passes/HairModule.hh>
#include <Renderer/ForwardRenderer/Passes/MotionBlurModule.hh>
#include <Renderer/ForwardRenderer/Passes/SmaaModule.hh>
#include <Renderer/ForwardRenderer/Passes/TemporalModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>
#include <Renderer/ForwardRenderer/Passes/TextRenderModule.hh>
#include <Renderer/ForwardRenderer/Passes/TonemapModule.hh>
#include <Renderer/ForwardRenderer/Passes/TransparencyModule.hh>
#include <Renderer/ForwardRenderer/Passes/MediaPlayer.hh>
#include <Renderer/ForwardRenderer/Passes/UserShaderModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>
#include <Renderer/ForwardRenderer/Passes/WaterSimulationModule.hh>
#include <Renderer/ForwardRenderer/Passes/WeatherModule.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    class WorldRenderState;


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

    /**
     * One view's graph and the modules that registered it. A new key gets a new state;
     * camera-dependent culling, targets and temporal histories live here, while persistent
     * geometry belongs to the world.
     */
    class WorldViewState final : public core::INonCopyable, public core::INonMoveable {
    public:
        explicit WorldViewState( const RenderGraphKey &key );

        auto SetCamera( const scene::Camera *camera ) -> void;
        auto SetWorldState( core::Ref<WorldRenderState> worldState ) -> void;

        /**
         * Retains the persistent render data associated with this view.
         *
         * @return Owning reference, or an empty reference when no world is bound.
         */
        MKT_NODISCARD auto GetWorldState() const -> core::Ref<WorldRenderState>;
        MKT_NODISCARD auto GetCamera() const -> const scene::Camera *;
        MKT_NODISCARD auto GetRenderResolution() const -> rhi::RenderResolution;

        ~WorldViewState();

    public:
        const RenderGraphKey mKey;
        const rhi::RenderResolution mTargetResolution;

        /**
         * Only transport and its denoiser use the SDK-selected input size.
         * Picking, overlays, prepass and presentation keep viewport dimensions.
         */
        const core::uint2 mTraceDimensions;

        // Scene prepass
        GeometryModule mGeometryManagement{};
        CameraModule mCameraPass{ mTargetResolution };
        PrepassModule mRenderPrepass{ mTargetResolution };
        SurfaceModule mSurfaces{ mTargetResolution };

        /** Shadows. */
        ShadowMappingModule mShadowMapping{};
        SunShadowModule mSunShadows{ rhi::GetRenderDimensions( mTargetResolution ) };

        // What the scene is made of.
        TerrainModule mTerrainModule{ mTargetResolution };
        GrassModule mGrassModule{ mTargetResolution };
        ImpostorModule mImpostorModule{ mTargetResolution };
        HairModule mHairModule{ mTargetResolution };
        TransparencyModule mTransparencyModule{ mTargetResolution };

        DecalModule mDecalModule{};
        ReflectionProbeModule mReflectionProbeModule{ mTargetResolution };
        AmbientLightModule mAmbientLight{};

        // Editor.
        MousePickingModule mMousePickingModule{ mTargetResolution };
        OutlineModule mSelectionOutline{ "SelectionOutline", mTargetResolution };

        /** The scene's OutlineComponents. */
        OutlineModule mSceneOutlines{ "Outline", mTargetResolution };

        // Lighting before shading.
        IndirectLightingModule mIndirectIlluminationModule{ mTargetResolution };
        DenoiserModule mDenoiserModule{ GetDenoiserInputSize( mKey ), rhi::GetRenderDimensions( mTargetResolution ) };

        /** Simulations */
        WaterSimulationModule mWaterSimulation{ mTargetResolution };

        /** Features of other modules ( particles ), one each, from ViewFeatureRegistry. */
        eastl::vector<eastl::unique_ptr<IViewFeature>> mFeatures{ ViewFeatureRegistry::Create( mTargetResolution ) };

        /** What the project's own shaders do. */
        UserShaderModule mUserShaders{ mTargetResolution };

        // Scene shading
        AtmosphereModule mAtmosModule{ mTargetResolution };
        VolumeModule mVolumeModule{};
        AirModule mAir{ mTargetResolution, mKey.mFogQuality };
        CloudsModule mCloudsModule{ mTargetResolution };
        WeatherModule mWeather{ mTargetResolution };

        MediaPlayer mMediaPlayer{};

        GeometryShadingModule mGeometryShading{ mTargetResolution };
        OpenPbrTablesModule mOpenPbrTables{};
        SubsurfaceScatteringModule mSubsurfaceScattering{};

        /** Environment map this graph's derived maps were made from. */
        material::MaterialHandle mSkyboxMaterial{};
        eastl::array<rhi::TextureHandle, 6> mSkyboxTextures{};
        material::SkyboxType mSkyboxType{ material::SkyboxType::eEquirectangular };
        bool mSkyboxStateInitialized{};
        core::u64 mSkyboxGraphRevision{};

        // Special effects
        GuiModule mGuiModule{ mTargetResolution };
        GameUiModule mGameUiModule{ mTargetResolution };

        // Final image.
        TonemapModule mTonemapModule{ mTargetResolution };
        TextRenderModule mTextRendering{ mTargetResolution };
        PostEffectsPass mPostEffectsPasses{ mTargetResolution };
        ShaderToyModule mShaderToyModule{ mTargetResolution };

        DisplayEffectsModule mDisplayEffectsModule{ mTargetResolution };
        TemporalModule mTemporal{ mTargetResolution, mKey.mTemporalQuality, mKey.mDlaa };
        SmaaModule mSmaa{ mTargetResolution };
        MotionBlurModule mMotionBlur{ mTargetResolution };
        FocusMeterModule mFocusMeter{};
        LightMeterModule mLightMeter{};
        LocalExposureModule mLocalExposure{};
        TextureRequestModule mTextureRequests{};
        DepthOfFieldModule mDepthOfFieldModule{ mTargetResolution };

        HelperModule mHelperModule{};
        PresentationModule mPresentationModule{ mTargetResolution };
        CaptureModule mCaptureModule{ mTargetResolution };
        ReferenceCaptureModule mReferenceCapture{};

        /** Ray tracing: each exists only in the mode that uses it. */
        eastl::unique_ptr<PathTracingModule> mPathTracing{};
        eastl::unique_ptr<RayTracingModule> mRayTracingPass{};

        /** Debug passes */
        bool mArmatureMeshesHidden{};
        /** Whether each pass the armature-only view hid was alive before, by name. */
        eastl::hash_map<eastl::string, bool> mArmatureHiddenPasses{};
        DebugModule mDebugPasses{ mTargetResolution };
        OverlayModule mOverlayModule{ mTargetResolution };
        MaterialModule mMaterialModule{ mTargetResolution };
        DebugOverlayModule mDebugOverlayModule{ mTargetResolution };

        eastl::unique_ptr<FrameGraph> mFrameGraph{};

    private:
        core::Ref<WorldRenderState> mWorldState{};
        const scene::Camera *mCamera{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_WORLD_VIEW_STATE_HH
