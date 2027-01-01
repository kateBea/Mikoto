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


#include <chrono>
#include <exception>

#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/TimeService.hh>
#include <Core/Types.hh>

#include <Memory/HeapAllocator.hh>

#include <Logging/Logger.hh>

#include <Material/PostProcessMaterial.hh>
#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ProbeVolumes/ProbeVolumeWorld.hh>
#include <Renderer/ForwardRenderer/ForwardPipeline.hh>
#include <Renderer/ForwardRenderer/ForwardRenderer.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#include <Scene/Component.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    // Passes that draw meshes; armature-only mode hides them and restores each one's state after.
    // The view features add theirs ( IViewFeature::GetSurfacePasses ).
    static constexpr eastl::array<core::cstr, 7> kSurfacePasses{
        "Terrain_RenderGeometry", "Terrain_Surface", "WaterSimulation_Render", "Grass_Render", "Hair_Render", "Hair_Splat", "Hair_Depth"
    };

    static constexpr core::cstr kWireframePass{ "WireframePass" };
    static constexpr core::cstr kInfiniteGridPass{ "InfiniteGrid" };
    static constexpr core::cstr kSelectionPass{ "ObjectSelection_Render" };
    static constexpr core::cstr kPrefilterPass{ "PrefilterPass" };
    static constexpr core::cstr kIrradiancePass{ "IrradiancePass" };

    static constexpr core::f32 kTemporalMipBias{ -0.5f };

    // NVIDIA asks for log2( rendered / shown ) - 1 ( DLSS Programming Guide, 3.5 ), and both are the same here.
    static constexpr core::f32 kDlaaMipBias{ -1.0f };

    static auto GetMaterialMipBias( const RenderGraphKey &key ) -> core::f32 {
        if ( key.mDlaa ) {
            return kDlaaMipBias;
        }

        return key.mTemporal && key.mTemporalQuality != TemporalQuality::eMedium ? kTemporalMipBias : 0.0f;
    }

    // An active post-process material with its own chromatic aberration replaces the renderer-wide one.
    static auto HasChromaticAberrationMaterial( const scene::World *scene ) -> bool {
        if ( !scene ) {
            return false;
        }

        for ( const auto [entity, tag, component]: scene->GetRegistry().view<scene::TagComponent, scene::PostProcessMaterialComponent>().each() ) {
            const auto handle{ component.GetMaterial() };
            const auto *material{ dynamic_cast<const material::PostProcessMaterial *>( handle.GetPtr() ) };

            if ( tag.IsActive() && material && material->IsChromaticAberrationEnabled() ) {
                return true;
            }
        }

        return false;
    }

    // The statistics overlay: editor viewports and the Game preview, never captures or thumbnails.
    static auto IsInfoOverlayShown( const SceneViewOptions &view ) -> bool {
        return view.mInfoOverlay && ( view.mEditorOverlays || view.mIsEditorView );
    }

    static auto GetGraphFlags( const SceneRendererFlags flags ) -> FrameGraphFlags {
        if ( !flags.Has( SceneRendererFlagsBits::EnableDebugInfo ) ) {
            return FrameGraphFlagsBits::None;
        }

        return FrameGraphFlagsBits::EnableDebugResources | FrameGraphFlagsBits::EnableStatistics |
               FrameGraphFlagsBits::EnableDebugNames | FrameGraphFlagsBits::EnableHooks;
    }

    static auto ShowsDebugOutput( const SceneViewOptions &view ) -> bool {
        return view.mFinalImage != FinalImageType::eTonemap_Output && view.mFinalImage != FinalImageType::ePostProcessAfterToneMapping;
    }

    // An output that the graph has no images for is the finished image.
    static auto WithoutMissingOutput( SceneRenderSettings settings, const SceneRendererFlags flags ) -> SceneRenderSettings {
        if ( !flags.Has( SceneRendererFlagsBits::EnableDebugInfo ) ) {
            settings.mView.mFinalImage = FinalImageType::eTonemap_Output;
        }

        return settings;
    }

    // Views of a buffer as a pass left it: with a moving film they would tremble.
    static auto ShowsRawBuffer( const FinalImageType type ) -> bool {
        switch ( type ) {
            case FinalImageType::eGBuffer_Color:
            case FinalImageType::eGBuffer_Emissive:
            case FinalImageType::eGBuffer_Normals:
            case FinalImageType::eGBuffer_Position:
            case FinalImageType::eWireframe:
            case FinalImageType::eDepthPrepass:
            case FinalImageType::eSsao:
            case FinalImageType::eRayTracedAmbientOcclusion:
            case FinalImageType::eDenoiserValidation:
            case FinalImageType::eOverdraw:
            case FinalImageType::eMeshlets:
            case FinalImageType::eMeshletsIndexed:
            case FinalImageType::eLevelsOfDetail:
            case FinalImageType::eVisibilityBuffer:
            case FinalImageType::eMotion:
            case FinalImageType::eTextureStreaming:
            case FinalImageType::eAmbientLight:
            case FinalImageType::eRadianceCache:
            case FinalImageType::eRadianceCacheState:
            case FinalImageType::eVirtualClusters:
            case FinalImageType::eVirtualGroups:
            case FinalImageType::eVirtualLevels:
            case FinalImageType::eTriangleSize:
            case FinalImageType::eShadowPages:
            case FinalImageType::eShadowTexels:
            case FinalImageType::eShadowKept:
            case FinalImageType::eShadowTiles:
            case FinalImageType::eShadingRate:
                return true;
            default:
                return false;
        }
    }

    static auto GetMeshletDebugMode( const FinalImageType type ) -> MeshletDebugMode {
        switch ( type ) {
            case FinalImageType::eMeshlets: return MeshletDebugMode::eMeshlets;
            case FinalImageType::eMeshletsIndexed: return MeshletDebugMode::eMeshletsIndexed;
            case FinalImageType::eLevelsOfDetail: return MeshletDebugMode::eLevelsOfDetail;
            default: return MeshletDebugMode::eOff;
        }
    }

    // The cascade tint is a renderer setting that works under any output.
    static auto GetShadowDebugView( const SceneRenderSettings &settings ) -> ShadowDebugView {
        return settings.mVisualizeCascades ? ShadowDebugView::eCascades : ShadowDebugView::eOff;
    }

    static auto GetReflectionProbeDebugView( FinalImageType type ) -> ReflectionProbeDebugView {
        switch ( type ) {
            case FinalImageType::eReflectionProbes: return ReflectionProbeDebugView::eReflections;
            case FinalImageType::eReflectionProbeCoverage: return ReflectionProbeDebugView::eCoverage;
            default: return ReflectionProbeDebugView::eNone;
        }
    }

    static auto GetLuminanceView( const FinalImageType type ) -> LuminanceView {
        switch ( type ) {
            case FinalImageType::eLuminance: return LuminanceView::eLuminance;
            case FinalImageType::eLightness: return LuminanceView::eLightness;
            case FinalImageType::eLightnessDifference: return LuminanceView::eDifference;
            case FinalImageType::eExposureColors: return LuminanceView::eExposure;
            default: return LuminanceView::eOff;
        }
    }

    // DLSS ray-reconstruction input previews need the guide images.
    static auto IsDenoiserGuideView( const FinalImageType type ) -> bool {
        return type >= FinalImageType::eDenoiserColor && type <= FinalImageType::eDenoiserRoughness;
    }

    static auto SetPassEnabled( FrameGraph &graph, const core::cstr pass, const bool enabled ) -> void {
        if ( !graph.IsPassPresent( pass ) ) {
            return;
        }

        if ( enabled ) {
            graph.EnablePass( pass );
        }
        else {
            graph.DisablePass( pass );
        }
    }

    ForwardRenderer::ForwardRenderer( const SceneRendererCreateInfo &createInfo )
        : mDevice{ createInfo.mDevice },
          mGpuView{ RenderSystem::Get()->GetContext()->GetGpuProfiler().AddView( createInfo.mName ) },
          mFlags{ createInfo.mFlags } {
        auto settings{ mSettings };
        settings.mQuality = createInfo.mQuality;
        ApplySettings( settings );
        mSettings = mRequested;

        // A state without a graph until Initialize().
        mState = eastl::make_shared<WorldViewState>( RenderGraphKey{ .mResolution = mSettings.mQuality.mResolution, .mFlags = mFlags } );
    }

    // Graph state.

    // From here on the pipelines of a graph are worth storing at once.
    static constexpr std::chrono::seconds kLongBuild{ 5 };

    // Shaders that were built before are ready within this time, and no other picture has to stand in for them.
    static constexpr std::chrono::milliseconds kStandInDelay{ 1000 };

    // What is left of the clusters' memory for their pages while rays meet them, too.
    static constexpr core::f32 kPageShareWithRays{ 0.5f };

    // How many frames a scene must have asked for the same features before their shaders are built.
    static constexpr core::u32 kSettleFrames{ 30 };

    auto ForwardRenderer::HasRayTracingPipelines() const -> bool {
        return mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
               mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines );
    }

    auto ForwardRenderer::CanDrawClusters() const -> bool {
        return mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::MeshShaders ) &&
               mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::MeshShaders );
    }

    auto ForwardRenderer::CanComputeClusters() const -> bool {
        return CanDrawClusters() && mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BufferInt64Atomics );
    }

    auto ForwardRenderer::HasRayQueries() const -> bool {
        return mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayQueries ) &&
               mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayQueries );
    }

    auto ForwardRenderer::GetRequestedTraceDimensions() const -> eastl::optional<core::uint2> {
        const auto viewport{ GetRenderDimensions( mSettings.mQuality.mResolution ) };
        const auto denoiser{ GetFrameDenoiserSettings() };

        if ( !denoiser.mEnabled || denoiser.mBackend != DenoiserBackend::eDlss || denoiser.mDlssInputResolution == DlssInputResolution::eNative ) {
            return viewport;
        }

        const auto sizes{ mDevice->GetDenoiserInputSizes( rhi::DenoiserDescription{
            .mType = rhi::ImageDenoiserType::eDlssRayReconstruction,
            .mOutputSize = viewport,
        } ) };

        if ( sizes.mSupport == rhi::DenoiserSupport::ePreparing ) {
            return eastl::nullopt;
        }

        if ( sizes.mSupport != rhi::DenoiserSupport::eAvailable ) {
            return viewport;
        }

        switch ( denoiser.mDlssInputResolution ) {
            case DlssInputResolution::eMinimum:
                return sizes.mMinimum;
            case DlssInputResolution::eMaximum:
                return sizes.mMaximum;
            default:
                return sizes.mOptimal;
        }
    }

    auto ForwardRenderer::MakeGraphKey( const SceneRequirements &requirements, const core::uint2 traceDimensions ) const -> RenderGraphKey {
        const auto &settings{ mSettings };
        const auto denoiser{ GetFrameDenoiserSettings() };
        const auto rayTracing{ GetRayTracingSetup( settings ) };
        const bool denoised{ denoiser.mEnabled };

        // The path tracer averages its own samples, and captures want every picture for itself.
        const bool needsSmoothing{ !rayTracing.mPathTracingEnabled && !settings.mSceneRadianceOutput };
        const bool dlaa{ needsSmoothing && settings.mQuality.mAntiAliasing == AntiAliasing::eDlaa && !mHasDlaaFailed && GetDlaaSupport( *mDevice ) == rhi::DenoiserSupport::eAvailable };
        
        // Ours stands in for the network where that doesn't run, and until it is there.
        const bool temporal{ needsSmoothing && ( settings.mQuality.mAntiAliasing == AntiAliasing::eTemporal || settings.mQuality.mAntiAliasing == AntiAliasing::eDlaa ) };

        // ReSTIR and the radiance cache work on the denoisers' frame, in compute passes that trace with ray queries.
        const bool hasIndirectRays{ !rayTracing.mPathTracingEnabled && HasRayTracingPipelines() &&
                                    ( rayTracing.TracesIndirectLight() || rayTracing.mReflectionsEnabled ) };
        const bool sampledLamps{ !rayTracing.mPathTracingEnabled && rayTracing.SamplesLamps() && denoised && denoiser.HasMemory() && HasRayTracingPipelines() && HasRayQueries() };
        const bool restir{ rayTracing.mPathTracingEnabled && ( denoised || denoiser.mShowsGuides ) && HasRayQueries() };

        const bool showsOcclusion{ settings.mView.mFinalImage == FinalImageType::eRayTracedAmbientOcclusion };
        const bool tracesRays{ !rayTracing.mPathTracingEnabled && HasRayTracingPipelines() &&
                               ( rayTracing.mShadowsEnabled || rayTracing.mReflectionsEnabled || rayTracing.mAmbientOcclusionEnabled || showsOcclusion ||
                                 rayTracing.mIndirectLighting == IndirectLighting::eRayTraced || requirements.mProbeBake || requirements.mUserShaders.mNeedsRays ) };

        const bool canUseClusters{ settings.mVirtualGeometryEnabled && GetShadingPath( settings ) == ShadingPath::eDeferred && !rayTracing.mPathTracingEnabled && CanDrawClusters() };

        RenderGraphKey key{
            .mResolution = settings.mQuality.mResolution,
            .mTraceDimensions = traceDimensions,
            .mMultisampling = settings.mQuality.GetSceneMultisampling(),
            .mTemporal = temporal,
            .mTemporalQuality = temporal && !dlaa ? settings.mTemporalAntiAliasing.mQuality : TemporalQuality{},
            .mDlaa = dlaa,
            .mSmaa = needsSmoothing && settings.mQuality.mAntiAliasing == AntiAliasing::eSmaa,
            .mMotionBlur = needsSmoothing && settings.mMotionBlur.mEnabled && settings.mMotionBlur.mShutterAngle > 0.0f,
            .mShadowQuality = settings.mQuality.mShadowQuality,
            .mCascadedShadows = settings.mQuality.mCascadedShadowsEnabled,
            .mShadowMethod = rayTracing.mPathTracingEnabled ? ShadowMethod::eConventional : settings.mShadowMethod,
            .mSunRays = !rayTracing.mPathTracingEnabled && rayTracing.mShadowsEnabled && HasRayTracingPipelines() && HasRayQueries(),
            .mRayTracingPipelines = HasRayTracingPipelines(),
            .mTracesRays = tracesRays,
            .mTracedOcclusion = showsOcclusion || ( tracesRays && rayTracing.mAmbientOcclusionEnabled ),
            .mPathFeatures = tracesRays || rayTracing.mPathTracingEnabled ? requirements.mPathFeatures : 0u,

            // OIDN needs noise that differs from pixel to pixel.
            .mHalfResolutionIndirect = ( hasIndirectRays || sampledLamps ) && rayTracing.mIndirectQuality != IndirectLightingQuality::eBest &&
                !denoiser.Uses( DenoiserBackend::eOidn ),
            .mPathTracing = rayTracing.mPathTracingEnabled,
            .mRayQueryCompute = rayTracing.mRayQueryComputeEnabled && HasRayQueries(),
            .mOpenPbrOracle = rayTracing.mOpenPbrOracleEnabled,
            .mPathAovs = rayTracing.mPathTracingEnabled && rayTracing.mPathAovsEnabled,
            .mAdaptiveSampling = rayTracing.mPathTracingEnabled && rayTracing.mAdaptiveSamplingEnabled,
            .mRestirDirect = ( restir && rayTracing.mRestirDirectEnabled ) || sampledLamps,

            // Raster's indirect light always resamples where a denoiser with a memory follows: others take what
            // neighbors share for detail.
            .mRestirIndirect = ( restir && rayTracing.mRestirIndirectMode == RestirIndirectMode::eFirstBounce ) ||
                ( hasIndirectRays && rayTracing.TracesIndirectLight() && denoised && denoiser.HasMemory() && HasRayQueries() ),
            .mRestirPaths = restir && rayTracing.mRestirIndirectMode == RestirIndirectMode::ePaths,
            .mIndirectLighting = rayTracing.mPathTracingEnabled ? IndirectLighting::eEnvironment
                : rayTracing.mIndirectLighting == IndirectLighting::eRayTraced && !HasRayQueries() ? IndirectLighting::eProbeVolumes : rayTracing.mIndirectLighting,
            .mProbeBake = requirements.mProbeBake && !rayTracing.mPathTracingEnabled && !settings.mSceneRadianceOutput && HasRayQueries() && HasRayTracingPipelines(),
            
            // ReSTIR PT ends the input's paths after their first bounce: no path would reach the cache.
            .mRadianceCache = ( restir && rayTracing.mRadianceCacheEnabled && rayTracing.mRestirIndirectMode != RestirIndirectMode::ePaths ) ||
                ( ( hasIndirectRays || rayTracing.mIndirectLighting == IndirectLighting::eRayTraced ) && !rayTracing.mPathTracingEnabled && HasRayQueries() ),
            .mPathGuiding = rayTracing.mPathTracingEnabled && rayTracing.mPathGuidingEnabled,
            .mDisplayEncoding = settings.mDisplay.mEncoding,
            .mFullFloatLight = requirements.mDarkView,
            .mOcclusionCulling = settings.mOcclusionCullingEnabled,
            .mVirtualGeometry = canUseClusters,
            .mPlantClusters = canUseClusters && settings.mPlantClustersEnabled,
            .mComputeClusters = canUseClusters && settings.mComputeClustersEnabled && CanComputeClusters(),
            .mMaskClusters = canUseClusters || ( rayTracing.mPathTracingEnabled && rayTracing.mClustersEnabled && CanDrawClusters() ),
            .mShadingPath = rayTracing.mPathTracingEnabled ? ShadingPath::eForward : GetShadingPath( settings ),
            
            // The path tracer has a real lens, unless a denoiser needs a sharp picture to follow.
            .mDepthOfField = settings.mQuality.mDepthOfField != DepthOfFieldQuality::eOff && ( !rayTracing.mPathTracingEnabled || denoiser.HasMemory() ),
            .mAmbientOcclusion = settings.mQuality.mAmbientOcclusion,
            .mGtaoDenoisePasses = settings.mAmbientOcclusion.mGtao.mDenoisePasses,
            .mScreenSpaceReflections = settings.mScreenSpaceReflections.mEnabled,
            .mScreenSpaceReflectionsHalfResolution = settings.mScreenSpaceReflections.mHalfResolution,
            .mCloudsTraceResolution = settings.mClouds.mTraceResolution,
            .mCloudFieldResolution = settings.mClouds.mFieldResolution,
            .mCloudShadowMapResolution = settings.mClouds.mShadowMapResolution,
            .mDenoiser = denoised,
            .mDenoiserBackend = denoiser.mBackend,
            .mDenoiserComparison = denoiser.mComparison,
            .mDenoiserHandOff = denoiser.mHandOffSamples > 0,
            .mLightChange = denoiser.Uses( DenoiserBackend::eNrd ) && HasRayQueries(),
            .mShowsGuides = denoiser.mShowsGuides,
            .mFlags = mFlags,
            .mMeshletView = GetMeshletDebugMode( settings.mView.mFinalImage ),
            .mSceneRadianceOutput = settings.mSceneRadianceOutput,
            .mOverlays = IsInfoOverlayShown( settings.mView ) || settings.mView.mGpuOverlay != GpuOverlayDetail::eOff,
            .mEnvironment = requirements.mEnvironment,
            .mSubsurface = requirements.mSubsurface,
            .mBehindHair = requirements.mBehindHair,
            .mFog = requirements.mFog,
            .mSmoke = requirements.mSmoke,
            .mWeather = requirements.mWeather,
            .mFogQuality = requirements.mFog || requirements.mSmoke ? settings.mFogQuality : FogQuality::eMedium,
            .mGlassBehindAir = ( requirements.mFog || requirements.mSmoke || requirements.mHaze ) && !rayTracing.mPathTracingEnabled &&
                settings.mQuality.GetSceneMultisampling() != rhi::Multisampling::eMsaaX1,
            .mCloudVolumes = requirements.mCloudVolumes,
            .mCloudLighting = requirements.mCloudLighting,
            .mWaterRefractionPlanes = requirements.mWaterRefractionPlanes,
            .mTerrainVirtualTexture = requirements.mTerrainVirtualTexture,
            .mGameUiLayers = requirements.mGameUiLayers,
            .mTransparency = {
                .mOrderIndependent = settings.mTransparency.mMethod == TransparencyMethod::eOrderIndependent &&
                    settings.mQuality.GetSceneMultisampling() == rhi::Multisampling::eMsaaX1 && !rayTracing.mPathTracingEnabled,
                .mCellSize = settings.mTransparency.mCellSize,
                .mSlices = settings.mTransparency.mSlices,
                .mColored = settings.mTransparency.mColored,
            },
            .mShaderRevision = RenderSystem::Get().GetShaderRevision(),
            .mUserShaders = requirements.mUserShaders,
        };

        // Options count only for the denoisers in use.
        if ( denoiser.Uses( DenoiserBackend::eNrd ) ) {
            key.mNrdType = denoiser.mType;
        }

        if ( denoiser.Uses( DenoiserBackend::eOidn ) ) {
            key.mOidnQuality = denoiser.mOidnQuality;
        }

        if ( denoiser.Uses( DenoiserBackend::eDlss ) ) {
            key.mDlssInputResolution = denoiser.mDlssInputResolution;
            key.mDlssPreset = denoiser.mDlssPreset;
        }

        return key;
    }

    auto ForwardRenderer::CreateRenderState( const RenderGraphKey &key ) -> eastl::shared_ptr<WorldViewState> {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Views" };

        auto state{ eastl::make_shared<WorldViewState>( key ) };
        auto &geometry{ state->mGeometryManagement };

        // Camera occlusion trims raster draw streams, never the tracing or shadow geometry.
        geometry.SetOcclusionCullingEnabled( key.mOcclusionCulling && !key.mPathTracing );
        geometry.SetImpostorsEnabled( !key.mPathTracing );
        geometry.SetVirtualGeometryEnabled( key.mVirtualGeometry );
        geometry.SetComputeClustersEnabled( key.mComputeClusters );
        geometry.SetPlantClustersEnabled( key.mPlantClusters );
        geometry.SetMaskClustersEnabled( key.mMaskClusters );
        state->mShadowMapping.SetVirtualGeometryEnabled( key.mVirtualGeometry, key.mPlantClusters );
        state->mImpostorModule.SetGeometryManager( geometry );

        // Path tracing draws its few guides instead.
        state->mRenderPrepass.SetVisibilityBufferEnabled( !key.mPathTracing );
        state->mPostEffectsPasses.SetGtaoSettings( mSettings.mAmbientOcclusion.mGtao );
        state->mPostEffectsPasses.SetCortaoSettings( mSettings.mAmbientOcclusion.mCortao );
        state->mPostEffectsPasses.SetSsaoSettings( mSettings.mAmbientOcclusion.mSsao );

        const auto denoiser{ GetFrameDenoiserSettings() };
        state->mDenoiserModule.SetSettings( denoiser );

        if ( state->mPathTracing ) {
            state->mPathTracing->GetRayTracingModule().SetDenoiserSettings( denoiser );
        }

        if ( state->mRayTracingPass ) {
            state->mRayTracingPass->SetDenoiserSettings( denoiser );
        }

        state->mTransparencyModule.SetLayout( key.mTransparency );
        state->mShadowMapping.SetShadowMapsQuality( key.mShadowQuality );
        state->mShadowMapping.SetCascadedShadowsEnabled( key.mCascadedShadows );
        state->mShadowMapping.SetShadowMethod( key.mShadowMethod );
        state->mShadowMapping.SetAveraged( key.mTemporal );
        state->mSunShadows.SetAveraged( key.mTemporal );
        state->mSunShadows.SetSoftShadows( HasSoftShadows( key.mShadowQuality ) );
        state->mPostEffectsPasses.SetAveraged( key.mTemporal );
        state->mShadowMapping.SetShadowMappDistance( mSettings.mShadowDistance );

        // Hybrid overlays attach the viewport's single-sample depth even when raster MSAA is set.
        state->mGeometryShading.SetMultisampling( key.mPathTracing ? rhi::Multisampling::eMsaaX1 : key.mMultisampling );
        state->mGeometryShading.SetColorStorageRequired( key.mTemporal );

        // Averaging frames softens textures but also resolves finer ones.
        geometry.SetMaterialMipBias( GetMaterialMipBias( key ) );
        state->mGeometryShading.SetEnvironmentAllocated( key.mEnvironment,
            key.mSceneRadianceOutput ? GeometryShadingModule::kCaptureSkyboxSize : GeometryShadingModule::kSkyboxSize );

        // Mesh draw registration captures geometry references: bind consumers first.
        state->mMousePickingModule.SetGeometryManager( geometry );

        for ( auto *mask: { &state->mMousePickingModule.GetMaskPass(), &state->mSceneOutlines.GetMaskPass(), &state->mSelectionOutline.GetMaskPass() } ) {
            mask->SetGeometryManager( geometry );
            mask->SetDrawers( { &state->mTerrainModule, &state->mWaterSimulation, &state->mHairModule } );
        }

        // Picks know from depth what is in front, for which the meshes themselves will do.
        for ( auto *outlines: { &state->mSceneOutlines, &state->mSelectionOutline } ) {
            outlines->GetMaskPass().SetClustersEnabled( key.mMaskClusters );
        }

        state->mCloudsModule.SetGeometryManager( geometry );
        geometry.SetAccelerationBuildInputEnabled( key.mRayTracingPipelines );

        if ( state->mRayTracingPass ) {
            state->mRayTracingPass->SetGeometryManager( geometry );
            state->mRayTracingPass->SetTerrain( &state->mTerrainModule );
            state->mRayTracingPass->SetWater( &state->mWaterSimulation );
            state->mRayTracingPass->SetGrass( &state->mGrassModule );
            state->mRayTracingPass->SetHair( &state->mHairModule );
        }

        if ( state->mPathTracing ) {
            state->mPathTracing->GetRayTracingModule().SetGeometryManager( geometry );
            state->mPathTracing->GetRayTracingModule().SetTerrain( &state->mTerrainModule );
            state->mPathTracing->GetRayTracingModule().SetWater( &state->mWaterSimulation );
            state->mPathTracing->GetRayTracingModule().SetGrass( &state->mGrassModule );
            state->mPathTracing->GetRayTracingModule().SetHair( &state->mHairModule );
        }

        state->mDebugPasses.SetMeshletDebugMode( key.mMeshletView );

        state->mFrameGraph = FrameGraph::Create( mDevice, RenderSystem::Get().GetShaderLibrary(), GetGraphFlags( key.mFlags ) );
        state->mFrameGraph->GetOrCreate<GeomShadingModuleInfo>().mLightFormat = key.mFullFloatLight ? rhi::Format::eRGBA32_FLOAT : rhi::Format::eRGBA16_FLOAT;
        state->mFrameGraph->SetGpuProfiler( RenderSystem::Get()->GetContext()->GetGpuProfiler(), mGpuView );
        state->mUserShaders.SetScene( mInputs.mWorld );
        RegisterForwardPipeline( *state, mSettings, mDevice );
        return state;
    }

    auto ForwardRenderer::ActivateRenderState( eastl::shared_ptr<WorldViewState> state ) -> void {
        mState = eastl::move( state );
        mHasSceneOutput = false;
    }

    auto ForwardRenderer::UpdateRenderState( const RenderGraphKey &key, RenderStateBuild &build ) -> bool {
        MKT_BEGIN_PROFILER();

        const bool isInUse{ mState->mFrameGraph && mState->mKey == key };

        if ( build.mCompilation.valid() ) {
            if ( build.mCompilation.wait_for( std::chrono::seconds{ 0 } ) != std::future_status::ready ) {
                return isInUse;
            }

            auto state{ eastl::move( build.mState ) };

            try {
                build.mCompilation.get();
            } catch ( const std::exception &error ) {
                build.mFailedKey = state->mKey;
                mRenderStateError = error.what();
                MKT_CORE_LOGGER_ERROR( "Cannot rebuild scene render targets: {}. Keeping the previous targets.", error.what() );
                return isInUse;
            }

            // Settings can change while compiling: never publish a graph for an old key.
            if ( isInUse || state->mKey != key ) {
                return isInUse;
            }

            ActivateRenderState( eastl::move( state ) );
            return true;
        }

        if ( isInUse || build.mFailedKey == key ) {
            return isInUse;
        }

        try {
            // Registration stays on the render thread. Its callbacks hold the new modules;
            // the worker captures no renderer or scene pointer.
            build.mState = CreateRenderState( key );
            build.mStart = std::chrono::steady_clock::now();
            build.mFailedKey.reset();
            build.mCompilation = std::async( std::launch::async, [state = build.mState, device = mDevice, start = build.mStart] {
                state->mFrameGraph->Compile();

                if ( std::chrono::steady_clock::now() - start > kLongBuild ) {
                    device->SavePipelines();
                }
            } );
        } catch ( const std::exception &error ) {
            build.mState.reset();
            build.mFailedKey = key;
            mRenderStateError = error.what();
            MKT_CORE_LOGGER_ERROR( "Cannot prepare scene render targets: {}. Keeping the previous targets.", error.what() );
        }

        return false;
    }

    auto ForwardRenderer::FindGraphKey( const scene::World *scene ) -> eastl::optional<RenderGraphKey> {
        const auto requirements{ GetSceneRequirements( scene ) };
        const auto traceDimensions{ GetRequestedTraceDimensions() };
        return traceDimensions ? eastl::make_optional( MakeGraphKey( requirements, *traceDimensions ) ) : eastl::nullopt;
    }

    auto ForwardRenderer::ChoosePathFeatures( core::u32 needed ) -> eastl::optional<core::u32> {
        if ( !mSettings.mRayTracing.mShaderSpecializationEnabled ) {
            return kPathFeaturesAll;
        }

        // Once a scene is traced, it says itself what it needs.
        if ( mHasSceneOutput && mState->mKey.UsesRays() ) {
            const auto &tracing{ mState->mPathTracing ? mState->mPathTracing->GetRayTracingModule() : *mState->mRayTracingPass };
            needed |= tracing.GetPathFeatures();
        }

        // Shaders that can do more than that serve as well, except for those that can do everything.
        for ( const auto *state: { mState.get(), mBuild.mState.get() } ) {
            if ( state && state->mKey.UsesRays() && state->mKey.mPathFeatures != kPathFeaturesAll && ( needed & ~state->mKey.mPathFeatures ) == 0 ) {
                return state->mKey.mPathFeatures;
            }
        }

        // While a scene loads, more come in with every object. A build is too long to begin with some of them.
        mSettledFrames = needed == mNeededFeatures ? mSettledFrames + 1 : 0;
        mNeededFeatures = needed;
        return mSettledFrames < kSettleFrames ? eastl::nullopt : eastl::make_optional( needed );
    }

    static auto WithoutRays( SceneRenderSettings settings ) -> SceneRenderSettings {
        auto &rays{ settings.mRayTracing };
        rays.mPathTracingEnabled = false;
        settings.mQuality.mRayTracedShadows = false;
        rays.mReflectionsEnabled = false;
        rays.mAmbientOcclusionEnabled = false;
        rays.mIndirectLighting = rays.mIndirectLighting == IndirectLighting::eRayTraced ? IndirectLighting::eEnvironment : rays.mIndirectLighting;

        auto &image{ settings.mView.mFinalImage };
        image = image == FinalImageType::eRayTracedAmbientOcclusion ? FinalImageType::eTonemap_Output : image;
        return settings;
    }

    // Probe volumes and the shaders of a project ask for rays whatever the settings say.
    static auto WithoutRays( RenderGraphKey key ) -> RenderGraphKey {
        key.mTracesRays = false;
        key.mTracedOcclusion = false;
        key.mPathFeatures = 0;
        key.mProbeBake = false;
        return key;
    }

    auto ForwardRenderer::PrepareRenderState( const scene::World *scene ) -> bool {
        MKT_BEGIN_PROFILER();

        const auto requested{ WithoutMissingOutput( mRequested, mFlags ) };
        mSettings = requested;
        auto key{ FindGraphKey( scene ) };

        // While DLSS prepares its input size, the current graph stays.
        if ( !key ) {
            mSettings = mIsStandingIn ? WithoutRays( requested ) : requested;
            return mState->mFrameGraph != nullptr;
        }

        const bool usesRays{ key->UsesRays() };
        const auto features{ usesRays ? ChoosePathFeatures( key->mPathFeatures ) : eastl::make_optional( 0u ) };
        key->mPathFeatures = features.value_or( key->mPathFeatures );

        if ( features && UpdateRenderState( *key, mBuild ) ) {
            mIsStandingIn = false;
            mRenderStateError.clear();

            // It has done its part; a build still under way ends on its own.
            if ( mStandInBuild.mCompilation.valid() && mStandInBuild.mCompilation.wait_for( std::chrono::seconds{ 0 } ) == std::future_status::ready ) {
                mStandInBuild = {};
            }

            return true;
        }

        const bool hasFailed{ mBuild.mFailedKey == key };

        if ( !usesRays ) {
            // A graph that can't be built leaves the one before in place.
            return hasFailed && mState->mFrameGraph;
        }

        // The shaders in use miss only something that came into the scene: better than no rays at all.
        auto current{ mState->mKey };
        current.mPathFeatures = key->mPathFeatures;

        if ( mState->mFrameGraph && current == *key ) {
            mIsStandingIn = false;
            return true;
        }

        const bool isLate{ mBuild.mCompilation.valid() && std::chrono::steady_clock::now() - mBuild.mStart > kStandInDelay };

        if ( features && !mIsStandingIn && !hasFailed && !isLate ) {
            return false;
        }

        mSettings = WithoutRays( requested );
        key = FindGraphKey( scene );
        mIsStandingIn = key && UpdateRenderState( WithoutRays( *key ), mStandInBuild );
        return mIsStandingIn;
    }

    auto ForwardRenderer::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        const auto start{ [this]( const SceneRenderSettings &settings ) {
            mSettings = settings;

            // While DLSS is still preparing, start at viewport size; a later frame rebuilds.
            const auto traceDimensions{ GetRequestedTraceDimensions().value_or( GetRenderDimensions( mSettings.mQuality.mResolution ) ) };
            auto state{ CreateRenderState( MakeGraphKey( GetSceneRequirements( nullptr ), traceDimensions ) ) };
            state->mFrameGraph->Compile();
            ActivateRenderState( eastl::move( state ) );
        } };

        // There is no picture yet that could stay, so settings that can't be built start without rays.
        const auto requested{ WithoutMissingOutput( mRequested, mFlags ) };

        try {
            start( requested );
        } catch ( const std::exception &error ) {
            mRenderStateError = error.what();
            MKT_CORE_LOGGER_ERROR( "Cannot prepare scene render targets: {}. Starting without ray tracing.", error.what() );
            start( WithoutRays( requested ) );
        }
    }

    auto ForwardRenderer::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        // The device and shader library must outlive any pending compilation.
        // Destroying the future joins its worker before releasing either graph.
        mBuild = {};
        mInputs = {};
        mStandInBuild = {};
        mEnvironment = {};
        
        mState->mFrameGraph = nullptr;
        mState->mSkyboxMaterial.Reset();
        mState->mSkyboxTextures = {};
        mState->mSkyboxStateInitialized = false;
        mState->mMousePickingModule.Invalidate();
        mState->mGeometryShading.SetSkyboxMaterial( material::MaterialHandle::CreateEmpty() );
        
        mLastRenderedScene = nullptr;

        mViewPrepared = false;
        mHasSceneOutput = false;
        
        mDevice = nullptr;

        ClearMaterialRequirementCache();
    }

    // Scene requirements.

    auto ForwardRenderer::ClearMaterialRequirementCache() -> void {
        // Release cache-owned material and scene-geometry references when the renderer
        // switches scenes or shuts down.
        mRequirementBindings.clear();
        mMaterialRequirements.clear();
        mRequirementCache.reset();
        mRequirementScene = nullptr;
        mRequirementChangesRevision = 0;
    }

    auto ForwardRenderer::GetMaterialRequirements( const scene::World *scene ) -> MaterialRequirements {
        const auto cache{ scene ? scene->GetGeometryCache() : nullptr };

        if ( mRequirementScene != scene || mRequirementCache != cache ) {
            ClearMaterialRequirementCache();
            mRequirementScene = scene;
            mRequirementCache = cache;
        }

        if ( !scene ) {
            return {};
        }

        const auto &changes{ scene->GetGeometryChanges() };
        bool isReset{};
        const auto pending{ changes->GetChangesSince( mRequirementChangesRevision, isReset ) };

        const auto unbind{ [this]( MaterialRequirementBinding &binding ) {
            if ( binding.mSource ) {
                --mMaterialRequirements.at( binding.mSource ).mBindings;
            }

            binding = {};
        } };

        // Full entity handles tell a recycled index apart. Owning one handle per unique
        // source also prevents pointer-identity reuse.
        const auto bind{ [&]( const entt::entity entity, const scene::MaterialComponent *component ) {
            const auto index{ entt::to_entity( entity ) };

            if ( index >= mRequirementBindings.size() ) {
                mRequirementBindings.resize( core::usize{ index } + 1 );
            }

            auto &binding{ mRequirementBindings[index] };

            if ( !component ) {
                if ( binding.mEntity == entity ) {
                    unbind( binding );
                }

                return;
            }

            const auto &source{ component->GetMaterialReference() };

            if ( binding.mEntity == entity && binding.mSource == source.GetPtr() ) {
                return;
            }

            unbind( binding );
            binding.mEntity = entity;
            binding.mSource = source.GetPtr();

            if ( source ) {
                auto [entry, inserted]{ mMaterialRequirements.try_emplace( source.GetPtr() ) };

                if ( inserted ) {
                    entry->second.mSource = source;
                }

                ++entry->second.mBindings;
            }
        } };

        const auto &registry{ scene->GetRegistry() };

        if ( isReset ) {
            for ( auto &binding: mRequirementBindings ) {
                unbind( binding );
            }

            for ( const auto [entity, component]: registry.view<scene::MaterialComponent>().each() ) {
                bind( entity, &component );
            }
        }
        else {
            // A moved object cannot change which materials need the allocation. Edits of the
            // materials themselves show in their revisions below.
            for ( const auto &change: pending ) {
                if ( change.mMembership ) {
                    bind( change.mEntity, registry.valid( change.mEntity ) ? registry.try_get<scene::MaterialComponent>( change.mEntity ) : nullptr );
                }
            }
        }

        mRequirementChangesRevision = changes->GetRevision();

        MaterialRequirements requirements{};

        for ( auto entry{ mMaterialRequirements.begin() }; entry != mMaterialRequirements.end(); ) {
            auto &requirement{ entry->second };

            if ( requirement.mBindings == 0 ) {
                entry = mMaterialRequirements.erase( entry );
                continue;
            }

            const auto *surface{ dynamic_cast<const material::SurfaceMaterial *>( requirement.mSource.GetPtr() ) };

            if ( surface && !surface->IsRevision( requirement.mRevision ) ) {
                requirement.mRevision = surface->GetRevision();
                // As UsesScreenSubsurface in base/Material_Helpers.slang.
                requirement.mNeedsSubsurface = ( surface->GetFeatures() & material::kOpenPbrFeatureSubsurface ) != 0 &&
                                              ( surface->GetFeatures() & material::kOpenPbrFeatureThinWalled ) == 0 &&
                                              surface->GetModel() == material::SurfaceModel::eOpenPbr && !surface->IsTransparent();
                requirement.mNeedsBehindHair = surface->GetModel() == material::SurfaceModel::eAnime && surface->GetAnime().mShowsThroughHair;
                requirement.mPathFeatures = RayTracingModule::GetMaterialFeatures( PackMaterialInfo( *surface ) ) |
                    ( surface->GetGraph()->GetProgram().mHeader.mOptions.w != 0 ? kPathFeatureMaterialGraph : 0u );
            }

            requirements.mSubsurface |= requirement.mNeedsSubsurface;
            requirements.mBehindHair |= requirement.mNeedsBehindHair;
            requirements.mPathFeatures |= requirement.mPathFeatures;
            ++entry;
        }

        return requirements;
    }

    // Half floats have steps of 6e-8 at their finest, and shader light of 1 is 10,000 nits. At this EV100, grey
    // lies fifty steps up; each stop below halves them, and the shadows of a moonlit scene turn into bands.
    static constexpr core::f32 kDarkestHalfFloatEv{ -2.0f };

    static auto IsDarkView( const scene::World *world, const scene::Camera *camera ) -> bool {
        if ( !world || !camera ) {
            return false;
        }

        return scene::GetDarkestEv( scene::GetViewExposure( world, camera ), camera->GetDepthOfFieldSettings().mAperture ) < kDarkestHalfFloatEv;
    }

    // What a scene has beside its materials that needs code of its own where rays are traced.
    static auto GetPathFeatures( const scene::World &scene ) -> core::u32 {
        const auto &registry{ scene.GetRegistry() };
        const auto has{ [&registry]<typename Component>( eastl::type_identity<Component> ) { return !registry.view<Component>().empty(); } };
        const bool hasWeather{ has( eastl::type_identity<scene::WeatherComponent>{} ) };
        const bool hasVolumes{ hasWeather || has( eastl::type_identity<scene::FogComponent>{} ) || has( eastl::type_identity<scene::SmokeComponent>{} ) || has( eastl::type_identity<scene::CloudComponent>{} ) };

        core::u32 features{};
        features |= has( eastl::type_identity<scene::LandscapeComponent>{} ) ? kPathFeatureTerrain : 0u;
        features |= has( eastl::type_identity<scene::GroomComponent>{} ) ? kPathFeatureHair : 0u;
        features |= has( eastl::type_identity<scene::WaterRenderComponent>{} ) ? kPathFeatureWater | kPathFeatureTransmission : 0u;
        features |= scene.GetSkySource() == scene::SkyLightSource::eAtmosphere ? kPathFeatureAtmosphere : 0u;
        features |= hasVolumes ? kPathFeatureVolumes : 0u;
        features |= hasWeather ? kPathFeatureWeather : 0u;
        return features;
    }

    auto ForwardRenderer::GetSceneRequirements( const scene::World *scene ) -> SceneRequirements {
        MKT_BEGIN_PROFILER();

        const bool pathTracing{ mSettings.mRayTracing.mPathTracingEnabled };
        const auto *skybox{ dynamic_cast<const material::SkyboxMaterial *>( mEnvironment.mSkybox.GetPtr() ) };
        const auto *registry{ scene ? &scene->GetRegistry() : nullptr };
        const bool landscapes{ registry && !registry->view<scene::LandscapeComponent>().empty() };

        // The path tracer reads the clouds' density as a medium; it needs their raster lighting
        // products only for grass on terrain.
        const auto clouds{ registry && mSettings.mClouds.mEnabled
            ? glm::min( core::as<core::u32>( registry->view<scene::CloudComponent>().size() ), kMaxCloudVolumes ) : 0u };

        const auto materials{ GetMaterialRequirements( scene ) };
        auto *probeVolumes{ scene ? scene->GetRenderState()->FindExtension<ProbeVolumeWorld>() : nullptr };

        return SceneRequirements{
            .mEnvironment = skybox && skybox->HasRequiredTextures(),
            .mSubsurface = !pathTracing && materials.mSubsurface,
            .mBehindHair = !pathTracing && materials.mBehindHair,
            .mFog = registry && !pathTracing && !( registry->view<scene::FogComponent>().empty() && registry->view<scene::WeatherComponent>().empty() ),
            .mWeather = registry && !registry->view<scene::WeatherComponent>().empty(),
            .mSmoke = registry && !pathTracing && !registry->view<scene::SmokeComponent>().empty(),
            .mHaze = scene && scene->GetSkySource() == scene::SkyLightSource::eAtmosphere && scene->GetAtmosphereSettings().mAerialPerspective,
            .mCloudVolumes = clouds,
            .mCloudLighting = clouds != 0 && ( !pathTracing || landscapes ),
            .mWaterRefractionPlanes = core::as<core::u32>( WaterRefractionModule::GetPlanes( scene ).size() ),
            .mTerrainVirtualTexture = TerrainVirtualTexture::IsRequired( pathTracing ? nullptr : scene ),
            .mProbeBake = probeVolumes && probeVolumes->GetBake(),
            // Kept once needed, too: post-process volumes come and go.
            .mDarkView = mState->mKey.mFullFloatLight || IsDarkView( scene, mInputs.mCamera ),
            // Kept once needed: menus open and close, and each change would rebuild the graph.
            .mGameUiLayers = mState->mKey.mGameUiLayers || GameUiModule::RequiresLayers( mInputs.mUiTarget ),
            // Pictures that light a scene leave them out.
            .mUserShaders = mSettings.mSceneRadianceOutput ? UserShaderRequirements{} : UserShaderModule::GetRequirements( scene ),
            .mPathFeatures = materials.mPathFeatures | ( scene ? GetPathFeatures( *scene ) : 0u ),
        };
    }

    // Frame preparation.

    auto ForwardRenderer::PrepareView( const ViewInputs &inputs ) -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Views" };

        mViewPrepared = false;

        if ( inputs.mWorld != mInputs.mWorld ) {
            mInputs.mWorld = inputs.mWorld;
            InvalidateSceneOutput();
        }

        mInputs = inputs;
        mEnvironment = GetSceneEnvironment( inputs.mWorld );

        const auto *scene{ inputs.mWorld };

        // Camera-relative rendering: when the world's origin moves, everything
        // drawn moves at once. Histories that reproject world positions start over, and the
        // world's caches of world-space data are rebuilt. Motion vectors stay correct: the
        // previous frame's camera and objects were both in the old origin's space.
        if ( scene && scene->GetOriginRevision() != mOriginRevision ) {
            mOriginRevision = scene->GetOriginRevision();
            scene->GetRenderState()->SynchronizeOrigin( mOriginRevision );
            mState->mIndirectIlluminationModule.ResetHistory();
            mState->mCloudsModule.ResetHistory();
            mState->mAir.ResetHistory();
            mState->mTemporal.ResetHistory();
            mState->mSunShadows.ResetHistory();
            mState->mGeometryShading.ResetHistory();
            ResetPathAccumulation();

            if ( mState->mRayTracingPass ) {
                mState->mRayTracingPass->ResetAccumulation();
                mState->mRayTracingPass->ForgetLastFrame();
            }
        }

        // Video frames change what the path tracer accumulates.
        if ( const auto revision{ mState->mMediaPlayer.PrepareFrame( inputs.mCamera ? scene : nullptr ) }; revision != mVideoRevision ) {
            ResetPathAccumulation();
            mVideoRevision = revision;
        }

        // A graph still compiling keeps the last image of the same world.
        const bool isReady{ PrepareRenderState( scene ) };

        if ( scene && inputs.mCamera ) {
            // Off-screen geometry can still reach rays or be bent into view; keep it
            // resident until those paths provide their own demands.
            const auto *sky{ scene->GetSkyLight() };
            const bool skyRays{ sky && sky->IsEnabled() && sky->IsOcclusionEnabled() && HasRayTracingPipelines() };
            scene->UpdateStreamingView( this, *inputs.mCamera,
                mRequested.mRayTracing.mPathTracingEnabled || skyRays || !WaterRefractionModule::GetPlanes( scene ).empty() );
        }

        if ( !isReady ) {
            return;
        }

        BindView();
        ApplyFrameSettings( mEnvironment );

        // The world's own graph prepares first: this view imports the storages it sizes.
        for ( const auto &feature: mState->mFeatures ) {
            feature->PrepareWorldGraph();
        }

        if ( auto *shaders{ scene ? scene->GetRenderState()->FindExtension<UserShaderWorld>() : nullptr } ) {
            shaders->PrepareWorldGraph();
        }

        mState->mHairModule.PrepareWorldGraph();
        mState->mWaterSimulation.PrepareWorldGraph();
        mState->mVolumeModule.PrepareWorldGraph( mInputs.mWorld, RenderSystem::Get().GetFrameIndex() );
        mState->mGeometryManagement.PrepareWorldGraph( RenderSystem::Get().GetFrameIndex() );

        for ( const auto &feature: mState->mFeatures ) {
            feature->PrepareFrame( *mState->mFrameGraph );
        }

        mState->mFrameGraph->PrepareResources(
            [this]( FGResourcePreparationContext &context, core::Blackboard &blackboard ) {
                mState->mGeometryManagement.PrepareWorld( context, blackboard );
            } );

        mState->mRenderPrepass.PrepareLights();

        // The lights are known now, so their maps can be.
        mState->mFrameGraph->PrepareResources(
            [this]( FGResourcePreparationContext &context, core::Blackboard &blackboard ) {
                if ( const auto *shadows{ blackboard.TryGet<ShadowMapInfo>() } ) {
                    mState->mShadowMapping.PrepareMaps( context, *shadows );
                    mState->mSunShadows.PrepareImages( context, blackboard );
                }
            } );

        mViewPrepared = true;
    }

    // Gives every module this frame's world and camera.
    auto ForwardRenderer::BindView() -> void {
        MKT_BEGIN_PROFILER();

        auto &state{ *mState };
        const auto *scene{ mInputs.mWorld };
        const auto *camera{ mInputs.mCamera };

        if ( scene != mLastRenderedScene ) {
            state.mMousePickingModule.Invalidate();
            mLastRenderedScene = scene;
        }

        if ( scene ) {
            RenderSystem::Get()->SetReportedScene( scene->GetName() );
        }

        state.mUserShaders.SetScene( scene );
        state.mUserShaders.SetCamera( camera );
        state.mMousePickingModule.SetScene( scene );
        state.mMousePickingModule.SetCamera( camera );

        for ( auto *outlines: { &state.mSceneOutlines, &state.mSelectionOutline } ) {
            outlines->GetMaskPass().SetScene( scene );
            outlines->GetMaskPass().SetCamera( camera );
        }

        state.SetWorldState( scene ? scene->GetRenderState() : core::Ref<WorldRenderState>{} );
        state.SetCamera( camera );
        state.mTextureRequests.SetWorld( scene ? MKT_ADDRESSOF( state.GetWorldState()->GetGeometry() ) : nullptr );

        state.mGuiModule.SetScene( scene, mInputs.mShowsOverlays );
        state.mGameUiModule.SetView( mInputs.mUiTarget, scene, camera );
        state.mRenderPrepass.SetScene( scene );
        state.mDecalModule.SetScene( scene );
        state.mReflectionProbeModule.SetScene( scene );
        state.mAmbientLight.SetView( scene, camera );
        state.mWaterSimulation.SetScene( scene );
        state.mPostEffectsPasses.SetScene( scene );
        state.mGeometryManagement.SetScene( scene );
        state.mDebugOverlayModule.SetScene( scene );
        state.mDebugPasses.SetScene( scene );
        state.mTerrainModule.SetScene( scene );
        state.mGrassModule.SetScene( scene );
        state.mImpostorModule.SetScene( scene );
        state.mGrassModule.SetTerrain( &state.mTerrainModule );
        state.mHairModule.SetScene( scene );
        state.mTextRendering.SetScene( scene );

        for ( const auto &feature: state.mFeatures ) {
            feature->SetScene( scene );
        }

        state.mDisplayEffectsModule.SetScene( scene );
        state.mGeometryShading.SetScene( scene );

        // Shadow maps serve raster-lit terrain and clipped water backgrounds; a traced
        // world with neither skips them.
        const bool landscapes{ scene && scene->HasAny<scene::LandscapeComponent>() };
        state.mShadowMapping.SetScene( state.mKey.mPathTracing && !landscapes && state.mKey.mWaterRefractionPlanes == 0 ? nullptr : scene );

        state.mShadowMapping.SetHair( state.mHairModule.GetWorld() );
        state.mSunShadows.SetScene( scene );

        // World rendering, picking and canvas projection share the camera snapshot.
        state.mAtmosModule.SetCamera( camera );
        state.mGuiModule.SetCamera( camera );

        if ( camera ) {
            const auto [viewportWidth, viewportHeight]{ camera->GetViewPort() };
            state.mOverlayModule.SetDisplayAspect( viewportHeight > 0.0f ? viewportWidth / viewportHeight : 0.0f );
        }
        state.mCameraPass.SetCamera( camera );
        state.mCameraPass.SetTime( scene ? scene->GetTime().mPreviewTime : 0.0 );
        state.mRenderPrepass.SetCamera( camera );
        state.mDecalModule.SetCamera( camera );
        state.mTextRendering.SetCamera( camera );

        for ( const auto &feature: state.mFeatures ) {
            feature->SetCamera( camera );
        }

        state.mShadowMapping.SetCamera( camera );
        state.mDebugOverlayModule.SetCamera( camera );
        state.mPostEffectsPasses.SetCamera( camera );
        state.mGeometryManagement.SetCamera( camera );
        state.mDisplayEffectsModule.SetCamera( camera );
        state.mFocusMeter.SetCamera( camera );
        state.mDepthOfFieldModule.SetCamera( camera );
        state.mWaterSimulation.SetCamera( camera );
        state.mTerrainModule.SetCamera( camera );
        state.mGrassModule.SetCamera( camera );
        state.mGeometryShading.SetCamera( camera );
        state.mImpostorModule.SetCamera( state.mKey.mPathTracing ? nullptr : camera );
        state.mHairModule.SetCamera( camera );
        state.mTransparencyModule.SetCamera( camera );
        state.mIndirectIlluminationModule.SetCamera( camera );

        BindFilmShift();
    }

    // Temporal anti-aliasing's place on the film, for everything that draws or reads the scene's picture.
    auto ForwardRenderer::BindFilmShift() -> void {
        auto &state{ *mState };

        // The next key asks for our own anti-aliasing instead.
        if ( const auto &error{ state.mTemporal.GetNetworkError() }; !mHasDlaaFailed && !error.empty() ) {
            MKT_CORE_LOGGER_ERROR( "DLAA stopped, TAA takes over: {}", error );
            mHasDlaaFailed = true;
        }

        state.mTemporal.Prepare( mInputs.mWorld, mInputs.mCamera, state.mKey.mTemporal && !ShowsRawBuffer( mSettings.mView.mFinalImage ) );

        const auto shift{ state.mTemporal.GetFilmShiftMatrix() };
        state.mCameraPass.SetFilmShift( shift );
        state.mGeometryManagement.SetFilmShift( shift );
        state.mIndirectIlluminationModule.SetFilmShift( shift );
        state.mTextRendering.SetFilmShift( shift );
        state.mDenoiserModule.SetFilmShift( state.mTemporal.GetFilmShift() );

        if ( state.mRayTracingPass ) {
            state.mRayTracingPass->SetFilmShift( shift );
        }
    }

    auto ForwardRenderer::GetEnvironmentScale() const -> core::f32 {
        return mEnvironment.mIntensity;
    }

    // Rays would meet the coarse version of meshes that keep only a stand-in, so they take the clusters then in any case.
    auto ForwardRenderer::GetFrameRayTracing() const -> RayTracingSetup {
        auto rayTracing{ GetRayTracingSetup( mSettings ) };
        rayTracing.mClustersEnabled |= mState->mGeometryManagement.HasStandIns();
        return rayTracing;
    }

    // This view's denoiser settings with everything decided that depends on the device and on what is traced.
    auto ForwardRenderer::GetFrameDenoiserSettings() const -> DenoiserSettings {
        auto denoiser{ mSettings.mDenoiser };
        const auto rayTracing{ GetRayTracingSetup( mSettings ) };
        const bool pathTracing{ rayTracing.mPathTracingEnabled };
        denoiser.mValidation = mSettings.mView.mFinalImage == FinalImageType::eDenoiserValidation;
        denoiser.mShowsGuides = pathTracing && IsDenoiserGuideView( mSettings.mView.mFinalImage );
        denoiser.mEnabled &= pathTracing || rayTracing.TracesIndirectLight() || rayTracing.mReflectionsEnabled || rayTracing.SamplesLamps();

        const auto withoutDlss{ MIKOTO_ENABLE_NRD ? DenoiserBackend::eNrd : DenoiserBackend::eOidn };

        if ( denoiser.mBackend == DenoiserBackend::eAutomatic ) {
            const auto support{ mDevice->GetDenoiserInputSizes( rhi::DenoiserDescription{
                .mType = rhi::ImageDenoiserType::eDlssRayReconstruction,
                .mOutputSize = GetRenderDimensions( mSettings.mQuality.mResolution ),
            } ).mSupport };
            denoiser.mBackend = support == rhi::DenoiserSupport::eAvailable ? DenoiserBackend::eDlss : withoutDlss;
        }

        // DLSS works on whole pictures, and indirect light over raster shading is only a part of one.
        if ( !pathTracing ) {
            denoiser.mHandOffSamples = 0;

            if ( denoiser.mBackend == DenoiserBackend::eDlss ) {
                denoiser.mBackend = withoutDlss;
            }

            if ( denoiser.mComparison == DenoiserComparison::eDlss ) {
                denoiser.mComparison = DenoiserComparison::eOff;
            }

            // Sampled lamps are nothing but noise without a denoiser that gathers frames.
            if ( MIKOTO_ENABLE_NRD && rayTracing.SamplesLamps() ) {
                denoiser.mEnabled = true;
                denoiser.mBackend = DenoiserBackend::eNrd;
            }
        }

        if ( !MIKOTO_ENABLE_OIDN || mDevice->GetGraphicsApi() != rhi::GraphicsAPI::eVulkan ) {
            denoiser.mHandOffSamples = 0;
        }

        return denoiser;
    }

    // An automatic view's exposure is only known a few frames late, which is soon enough for all who ask here. Until
    // then, and while its graph is built anew, the last one holds.
    auto ForwardRenderer::GetSeenExposure( const core::f32 configured ) const -> core::f32 {
        if ( scene::GetViewExposure( mInputs.mWorld, mInputs.mCamera ).mMode != scene::ExposureMode::eAutomatic ) {
            return configured;
        }

        // Reflections are seen in the world's own picture.
        if ( mSettings.mSceneRadianceOutput && mInputs.mWorld ) {
            const auto shown{ mInputs.mWorld->GetRenderState()->GetExposure() };
            return shown > 0.0f ? shown : configured;
        }

        const auto *post{ mState->mFrameGraph ? mState->mFrameGraph->GetBlackboard().TryGet<PostProcessModuleInfo>() : nullptr };

        if ( post && post->mMeteredExposure ) {
            return *post->mMeteredExposure;
        }

        return mExposure > 0.0f ? mExposure : configured;
    }

    // Pushes this frame's look, environment and settings into the modules.
    auto ForwardRenderer::ApplyFrameSettings( const SceneEnvironment &environment ) -> void {
        MKT_BEGIN_PROFILER();

        auto &state{ *mState };
        const auto look{ mInputs.mCamera ? mInputs.mCamera->GetLook() : scene::CameraLook{} };
        const auto background{ GetSceneBackground( look.mClearFlags ) };

        // Camera look.
        state.mGeometryShading.SetClearColor( rhi::Color{ look.mClearColor } );
        state.mGeometryShading.SetSkyboxBlur( look.mSkyboxBlur );
        state.mGeometryShading.SetRenderBackground( background );
        state.mAtmosModule.SetSkyVisible( background != SceneBackgroundType::eClearColor );

        const auto exposure{ GetExposureScale( scene::GetViewExposure( mInputs.mWorld, mInputs.mCamera ),
            mInputs.mCamera ? mInputs.mCamera->GetDepthOfFieldSettings().mAperture : scene::DepthOfFieldSettings{}.mAperture ) };
        state.mTonemapModule.SetExposure( exposure );

        mExposure = GetSeenExposure( exposure );
        state.mCameraPass.SetExposure( mExposure );
        state.mDenoiserModule.SetExposure( mExposure );
        state.mTemporal.SetExposure( mExposure );
        state.mPostEffectsPasses.SetExposure( mExposure );
        state.mLightMeter.SetExposure( mExposure );

        if ( mInputs.mWorld && !mSettings.mSceneRadianceOutput ) {
            mInputs.mWorld->GetRenderState()->SetExposure( mExposure );
        }

        if ( state.mPathTracing ) {
            state.mPathTracing->GetRayTracingModule().SetExposure( mExposure );
        }

        if ( state.mRayTracingPass ) {
            state.mRayTracingPass->SetExposure( mExposure );
        }
        state.mLightMeter.SetPoint( mSettings.mView.mLightMeterPoint );
        state.mTemporal.SetSharpness( mSettings.mTemporalAntiAliasing.mSharpness );
        state.mGeometryShading.SetGlintsSoftened( mSettings.mGlintsSoftened );
        state.mGeometryShading.SetOutlinesEnabled( mSettings.mOutlinesEnabled );
        state.mGeometryShading.SetSharesLight( mSettings.mSharedLightEnabled, state.mKey.mTemporal );
        state.mMotionBlur.SetShutter( mSettings.mMotionBlur.mShutterAngle / kFullShutterAngle );

        // World environment.
        state.mTonemapModule.SetToneMapping( environment.mToneMapper );
        state.mTonemapModule.SetDisplayOutput( mSettings.mDisplay );
        state.mGeometryShading.SetAmbientScale( environment.mIntensity );
        SetSkyboxMaterial( environment.mSkybox );

        // Quality settings that need no new graph.
        state.mShadowMapping.SetShadowMappDistance( mSettings.mShadowDistance );
        state.mSunShadows.SetContactLength( mSettings.mContactShadowsEnabled ? mSettings.mContactShadowLength : 0.0f );
        auto aberration{ mSettings.mChromaticAberration };
        aberration.mEnabled = aberration.mEnabled && !HasChromaticAberrationMaterial( mInputs.mWorld );
        state.mTonemapModule.SetChromaticAberration( aberration );

        mFocus.Update( mInputs.mWorld, mInputs.mCamera, state.mFrameGraph ? state.mFocusMeter.GetDistance( *state.mFrameGraph ) : eastl::nullopt,
            core::TimeService::Get()->GetTime() );
        state.mDepthOfFieldModule.SetFocusDistance( mFocus.GetDistance() );
        state.mDepthOfFieldModule.SetQuality( mSettings.mQuality.mDepthOfField, mSettings.mView.mFinalImage == FinalImageType::eDepthOfField );
        state.mDepthOfFieldModule.SetExposure( mExposure );
        state.mPostEffectsPasses.GetBloomSettings() = BloomSettings{ mSettings.mBloom, mSettings.mQuality.mBloom };
        state.mPostEffectsPasses.SetInfiniteGridSettings( mSettings.mInfiniteGrid, mSettings.mView.mInfiniteGridPlane );
        const auto &occlusion{ mSettings.mAmbientOcclusion };
        state.mPostEffectsPasses.SetGtaoSettings( occlusion.mGtao );
        state.mPostEffectsPasses.SetCortaoSettings( occlusion.mCortao );
        state.mPostEffectsPasses.SetSsaoSettings( occlusion.mSsao );
        state.mGeometryShading.SetEnableSsao( mSettings.mQuality.mAmbientOcclusion != AmbientOcclusionMethod::eNone );
        state.mGeometryShading.SetSsaoIntensity( occlusion.GetIntensity( mSettings.mQuality.mAmbientOcclusion ) );

        state.mGeometryManagement.SetCullingDebugCamera( mSettings.mVisualizeFrustum ? mInputs.mCullingDebugCamera : nullptr );
        state.mGeometryManagement.SetFrustumCullingEnabled( mSettings.mFrustumCullingEnabled );

        // Path tracing traces full meshes, unless rays meet clusters, and its guides must show the same surface.
        const bool raysMeetClusters{ GetFrameRayTracing().mClustersEnabled && VirtualRayGeometry::IsSupported() };
        const bool tracesFullMeshes{ state.mKey.mPathTracing && !raysMeetClusters };
        const auto [width, height]{ rhi::InferDimensions( state.mKey.mResolution ) };
        const core::f32 lodError{ tracesFullMeshes ? 0.0f : mSettings.mQuality.mLodError };
        state.mGeometryManagement.SetLevelsOfDetail( lodError, core::uint2{ width, height }, mSettings.mView.mFreezeLods );
        state.mGeometryManagement.SetForcedLevel( mSettings.mView.mForcedLod );

        // Rays build structures of their own from the clusters, which take about as much again.
        const bool isShared{ raysMeetClusters && ( state.mKey.mPathTracing || state.mRayTracingPass ) };
        state.mGeometryManagement.SetClusterMemoryShare( isShared ? mSettings.mClusterMemoryShare * kPageShareWithRays : mSettings.mClusterMemoryShare );
        state.mWaterSimulation.GetRefraction().SetLodError( lodError );
        ApplyViewOptions();
    }

    auto ForwardRenderer::ApplyViewOptions() -> void {
        auto &state{ *mState };
        auto &graph{ *state.mFrameGraph };
        const auto &view{ mSettings.mView };

        // The graph in use can still be one from before the flags changed.
        const auto finalImage{ WithoutMissingOutput( mSettings, state.mKey.mFlags ).mView.mFinalImage };

        // Output selection and the debug views it needs.
        state.mPresentationModule.SetFinalImageTarget( finalImage );
        state.mCameraPass.SetShadowDebugView( GetShadowDebugView( mSettings ) );
        state.mTonemapModule.SetLuminanceView( GetLuminanceView( finalImage ) );
        state.mDebugPasses.SetOverdrawDebugViewEnabled( finalImage == FinalImageType::eOverdraw );
        state.mDebugOverlayModule.SetPostProcessVolumeDebugEnabled( finalImage == FinalImageType::ePostProcessVolumes );

        const bool aoDebug{ finalImage == FinalImageType::eRayTracedAmbientOcclusion };

        if ( state.mRayTracingPass ) {
            state.mRayTracingPass->SetAmbientOcclusionDebug( aoDebug );
        }

        if ( state.mPathTracing ) {
            state.mPathTracing->GetRayTracingModule().SetAmbientOcclusionDebug( aoDebug );
        }

        // The wireframe pass serves both the overlay and the wireframe output.
        SetPassEnabled( graph, kWireframePass, finalImage == FinalImageType::eWireframe || view.mWireframeOverlay );
        state.mGeometryShading.SetMergeWireframeToFinalOutput( view.mWireframeOverlay );
        SetPassEnabled( graph, kInfiniteGridPass, view.mInfiniteGrid );

        // Outlines: the scene's own in every view, the selection where the editor names one.
        state.mReflectionProbeModule.SetDebug( GetReflectionProbeDebugView( finalImage ), view.mSelection );
        state.mSceneOutlines.GetSet().SetComponents( mInputs.mWorld );
        state.mSelectionOutline.GetSet().SetSelection( mInputs.mWorld, view.mSelection,
            { .mColor = mSettings.mSelectionOutlineColor, .mWidth = mSettings.mSelectionOutlineWidth, .mFade = mSettings.mSelectionOutlineFade } );

        // Editor overlays.
        state.mOverlayModule.SetInfo( IsInfoOverlayShown( view ), view.mInfoOverlayCorner );
        state.mOverlayModule.SetGpu( view.mGpuOverlay, view.mGpuOverlayCorner );
        state.mDebugOverlayModule.GetPhysicsSettings() = view.mPhysicsDebug;
        state.mDebugOverlayModule.GetSceneVolumeSettings() = view.mSceneVolumes;

        state.mMousePickingModule.SetDropHover( view.mHoverHighlight );

        const auto armatureMode{ view.mEditorOverlays ? view.mArmatureDebugMode : ArmatureDebugMode::eDisabled };
        const bool meshesVisible{ armatureMode != ArmatureDebugMode::eArmatureOnly };
        state.mDebugPasses.SetArmatureMode( armatureMode );
        state.mGeometryManagement.SetMeshesVisible( meshesVisible );

        if ( state.mRayTracingPass ) {
            state.mRayTracingPass->SetMeshesVisible( meshesVisible );
        }

        if ( state.mPathTracing ) {
            state.mPathTracing->GetRayTracingModule().SetMeshesVisible( meshesVisible );
        }

        // Armature-only hides the procedural draws and restores each one's state after;
        // simulations, background, grid, lights and UI keep running.
        const auto hide = [&]( core::cstr name ) {
            if ( !graph.IsPassPresent( name ) ) {
                return;
            }

            if ( !meshesVisible ) {
                if ( !state.mArmatureMeshesHidden ) {
                    state.mArmatureHiddenPasses[name] = graph.GetNodeControl().mNodes.at( name ).mIsAlive;
                }

                graph.DisablePass( name );
            }
            else if ( state.mArmatureMeshesHidden && state.mArmatureHiddenPasses[name] ) {
                graph.EnablePass( name );
            }
        };

        for ( const auto name: kSurfacePasses ) {
            hide( name );
        }

        for ( const auto &feature: state.mFeatures ) {
            for ( const auto name: feature->GetSurfacePasses() ) {
                hide( name );
            }
        }

        state.mArmatureMeshesHidden = !meshesVisible;

        // The G-buffer geometry pass is optional in path tracing: material previews,
        // raster-lit terrain and post-process materials reading normals need it.
        const bool materialPreview{ finalImage == FinalImageType::eGBuffer_Color || finalImage == FinalImageType::eGBuffer_Emissive ||
                                    finalImage == FinalImageType::eGBuffer_Normals || finalImage == FinalImageType::eGBuffer_Position ||
                                    GetReflectionProbeDebugView( finalImage ) != ReflectionProbeDebugView::eNone };
        const auto *scene{ mInputs.mWorld };
        const bool landscapeReceiver{ scene && scene->HasAny<scene::LandscapeComponent>() };
        const bool postProcessNormals{ state.mPostEffectsPasses.GetSceneNormalsRequired( scene ) };
        state.mRenderPrepass.SetGBufferGeometryEnabled( !state.mKey.mPathTracing || materialPreview || landscapeReceiver || postProcessNormals );
    }

    auto ForwardRenderer::SetSkyboxMaterial( material::MaterialHandle material ) -> void {
        MKT_BEGIN_PROFILER();

        auto &state{ *mState };
        auto *skybox{ material ? core::checked_cast<material::SkyboxMaterial *>( material.GetPtr() ) : nullptr };

        if ( skybox && !skybox->HasRequiredTextures() ) {
            material = material::MaterialHandle::CreateEmpty();
            skybox = nullptr;
        }

        eastl::array<rhi::TextureHandle, 6> textures{};
        const auto type{ skybox ? skybox->GetType() : material::SkyboxType::eEquirectangular };

        if ( skybox ) {
            if ( type == material::SkyboxType::eEquirectangular ) {
                textures[0] = skybox->GetEquirectangular();
            }
            else {
                for ( core::usize face{}; face < textures.size(); ++face ) {
                    textures[face] = skybox->GetFace( static_cast<material::SkyboxFace>( face ) );
                }
            }
        }

        // Rebuild the expensive maps only when their inputs change, including edits to the
        // same material. Ambient strength and camera clear flags do not change them.
        if ( state.mSkyboxStateInitialized && material == state.mSkyboxMaterial && type == state.mSkyboxType &&
             textures == state.mSkyboxTextures && ( !material || material->GetGraph()->GetRevision() == state.mSkyboxGraphRevision ) ) {
            return;
        }

        state.mSkyboxStateInitialized = true;
        state.mSkyboxMaterial = material;
        state.mSkyboxGraphRevision = material ? material->GetGraph()->GetRevision() : 0;
        state.mSkyboxType = type;
        state.mSkyboxTextures = textures;

        auto &graph{ *state.mFrameGraph };

        if ( material.IsEmpty() ) {
            // Derived maps belong to the previous environment. Keep them dormant until a
            // valid replacement schedules regeneration.
            state.mGeometryShading.SetSkyboxMaterial( material::MaterialHandle::CreateEmpty() );
            state.mGeometryShading.SetSkyboxPassesEnabled( graph, false );
            graph.DisablePass( kPrefilterPass );
            graph.DisablePass( kIrradiancePass );
            return;
        }

        // These passes sleep after every run; waking them runs them once more.
        state.mGeometryShading.SetSkyboxMaterial( material );
        graph.EnablePass( kPrefilterPass );
        graph.EnablePass( kIrradiancePass );
        state.mGeometryShading.SetSkyboxPassesEnabled( graph, true );
    }

    auto ForwardRenderer::GetEnvironmentFaces() const -> eastl::array<rhi::TextureHandle, 6> {
        eastl::array<rhi::TextureHandle, 6> textures{};

        if ( mState->mSkyboxType == material::SkyboxType::eCubeFaces ) {
            constexpr material::SkyboxFace faces[]{ material::SkyboxFace::eRight, material::SkyboxFace::eLeft,
                material::SkyboxFace::eTop, material::SkyboxFace::eBottom, material::SkyboxFace::eBack, material::SkyboxFace::eFront };

            for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                textures[face] = mState->mSkyboxTextures[static_cast<core::usize>( faces[face] )];
            }
        }

        return textures;
    }

    auto ForwardRenderer::Render() -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Views" };

        if ( !mViewPrepared || !mState->mFrameGraph ) {
            return;
        }

        auto &state{ *mState };
        const auto *scene{ mInputs.mWorld };
        const auto environmentScale{ GetEnvironmentScale() };

        // Here, on the state that renders: a rebuilt state may have replaced the prepared one.
        state.mPresentationModule.SetRadianceTarget( mInputs.mRadianceTarget, mInputs.mRadianceTargetInitialized );
        state.mGeometryManagement.SetStaticActorsOnly( mInputs.mStaticActorsOnly );

        for ( const auto &feature: state.mFeatures ) {
            feature->SetEnvironmentScale( environmentScale );
        }

        state.mWeather.Prepare( scene, mInputs.mCamera, environmentScale );
        const bool volumesChanged{ state.mVolumeModule.Prepare( scene ) };

        // A picture that gathers for long has to start again on other ground.
        if ( state.mPathTracing && state.mWeather.HasChanged() ) {
            state.mPathTracing->GetRayTracingModule().ResetAccumulation();
        }

        if ( volumesChanged ) {
            if ( state.mPathTracing ) {
                state.mPathTracing->GetRayTracingModule().ResetAccumulation();
            }

            if ( state.mRayTracingPass ) {
                state.mRayTracingPass->ResetAccumulation();
            }
        }

        if ( state.mRayTracingPass ) {
            state.mRayTracingPass->SetVolumeCount( state.mVolumeModule.GetCount() );
            state.mRayTracingPass->SetSceneRequired( state.mUserShaders.NeedsRays() );
        }

        if ( state.mKey.mUserShaders.IsAny() ) {
            state.mUserShaders.PrepareFrame();
        }

        const auto environment{ state.mSkyboxType == material::SkyboxType::eEquirectangular
            ? state.mSkyboxTextures[0] : rhi::TextureHandle::CreateEmpty() };

        if ( state.mKey.mPathTracing ) {
            if ( !PreparePathTracingFrame( environment, environmentScale ) ) {
                return;
            }
        }
        else {
            PrepareRasterFrame( environment, environmentScale );
            PrepareAir( environmentScale );
        }

        // Takes effect from this frame; scheduling is rebuilt every Execute().
        state.mFrameGraph->SetAsyncComputeEnabled( mSettings.mAsyncComputeEnabled );
        state.mFrameGraph->SetReadBarrierMergingEnabled( mSettings.mReadBarrierMergingEnabled );
        state.mFrameGraph->SetBarrierGroupingEnabled( mSettings.mBarrierGroupingEnabled );
        state.mFrameGraph->SetPassReorderingEnabled( mSettings.mPassReorderingEnabled );
        state.mFrameGraph->SetWorkloadBatchingEnabled( mSettings.mWorkloadBatchingEnabled );
        state.mFrameGraph->SetFineGrainedBarriersEnabled( mSettings.mFineGrainedBarriersEnabled );

        state.mGeometryManagement.ExecuteWorldGraph( RenderSystem::Get().GetFrameIndex() );
        state.mVolumeModule.ExecuteWorldGraph( RenderSystem::Get().GetFrameIndex() );

        // A capture waits for a graph that can take it.
        const bool takesPictures{ state.mKey.mFlags.Has( SceneRendererFlagsBits::EnableCaptures ) };

        if ( takesPictures && !mCapture.mFile.IsEmpty() && state.mCaptureModule.Arm( *state.mFrameGraph, mCapture ) ) {
            mCapture = {};
        }

        if ( takesPictures && mReferenceCaptureRequested ) {
            mReferenceCaptureRequested = false;

            if ( !state.mReferenceCapture.Arm( *state.mFrameGraph ) ) {
                MKT_CORE_LOGGER_ERROR( "Reference capture is already in flight." );
            }
        }

        state.mFrameGraph->Execute();

        if ( !state.mKey.mPathTracing ) {
            state.mWaterSimulation.CommitSimulation();
        }

        state.mFrameGraph->ExecuteReadbacks();
        state.mTextureRequests.Update();

        // The path tracer's automatic sample budget fills the GPU frame time the profiler measured.
        if ( state.mPathTracing ) {
            const auto &capture{ RenderSystem::Get()->GetContext()->GetGpuProfiler().GetCapture() };

            if ( const auto *view{ capture.FindView( mGpuView ) } ) {
                state.mPathTracing->GetRayTracingModule().SetMeasuredFrameTime( view->mMilliseconds, capture.mFrame );
            }
        }

        mHasSceneOutput = true;
    }

    auto ForwardRenderer::PreparePathTracingFrame( const rhi::TextureHandle &environment, const core::f32 environmentScale ) -> bool {
        const auto *camera{ mInputs.mCamera };

        if ( !camera ) {
            return false;
        }

        auto &state{ *mState };
        auto &pathTracing{ *state.mPathTracing };
        const auto *scene{ mInputs.mWorld };
        const auto look{ camera->GetLook() };

        const bool atmosphereChanged{ state.mAtmosModule.Prepare( scene, *state.mFrameGraph ) };
        PrepareSurfaceEnvironmentFrame( atmosphereChanged );

        // Fog volumes and clouds are the specialized path tracer's volume feature
        // ( kPathFeatureVolumes ). Clouds are traced through their own density, so a change
        // there restarts accumulation as a volume change does.
        const auto clouds{ state.mKey.mCloudVolumes ? state.mCloudsModule.GetCloudCount() : 0u };
        pathTracing.GetRayTracingModule().SetVolumeCount( state.mVolumeModule.GetCount() + clouds );

        if ( state.mKey.mCloudVolumes && state.mCloudsModule.HasDensityChanged() ) {
            pathTracing.GetRayTracingModule().ResetAccumulation();
        }

        const auto &atmosphere{ state.mFrameGraph->GetOrCreate<AtmosphereModuleInfo>() };
        pathTracing.SetAtmosphere( state.mAtmosModule.IsEnabled() ? &state.mAtmosModule.GetData() : nullptr,
            { state.mFrameGraph->GetTexture( atmosphere.mTransmittance ),
                state.mFrameGraph->GetTexture( atmosphere.mMultipleScattering ),
                state.mFrameGraph->GetTexture( atmosphere.mSkyView ) } );
        pathTracing.SetBackground( GetSceneBackground( look.mClearFlags ), look.mSkyboxBlur );
        pathTracing.SetEnvironmentFaces( GetEnvironmentFaces() );

        const auto denoiser{ GetFrameDenoiserSettings() };
        pathTracing.GetRayTracingModule().SetDenoiserSettings( denoiser );
        pathTracing.GetRayTracingModule().SetShutterOpen( mInputs.mShutterOpen );
        pathTracing.GetRayTracingModule().SetFocusDistance( mFocus.GetDistance() );
        pathTracing.Prepare( scene, camera, GetFrameRayTracing(), environment, environmentScale );
        state.mDenoiserModule.SetSettings( denoiser );
        state.mDenoiserModule.Prepare( scene, camera, pathTracing.GetRayTracingModule() );
        return true;
    }

    auto ForwardRenderer::PrepareRasterFrame( const rhi::TextureHandle &environment, const core::f32 environmentScale ) -> void {
        MKT_BEGIN_PROFILER();

        auto &state{ *mState };
        const auto *scene{ mInputs.mWorld };
        const auto *camera{ mInputs.mCamera };

        state.mShadowMapping.SetScene( scene );
        state.mIndirectIlluminationModule.SetSettings( mSettings.mScreenSpaceReflections );
        state.mTransparencyModule.SetSettings( mSettings.mTransparency );
        state.mIndirectIlluminationModule.Prepare( scene, camera, state.mRayTracingPass && mSettings.mRayTracing.mReflectionsEnabled );

        const bool atmosphereChanged{ state.mAtmosModule.Prepare( scene, *state.mFrameGraph ) };

        if ( auto *rayTracing{ state.mRayTracingPass.get() } ) {
            const auto &atmosphere{ state.mFrameGraph->GetOrCreate<AtmosphereModuleInfo>() };
            rayTracing->SetAtmosphere( state.mAtmosModule.IsEnabled() ? &state.mAtmosModule.GetData() : nullptr,
                { state.mFrameGraph->GetTexture( atmosphere.mTransmittance ),
                    state.mFrameGraph->GetTexture( atmosphere.mMultipleScattering ),
                    state.mFrameGraph->GetTexture( atmosphere.mSkyView ) } );
            rayTracing->SetEnvironmentFaces( GetEnvironmentFaces() );

            auto raySettings{ GetFrameRayTracing() };

            if ( const auto *sky{ scene ? scene->GetSkyLight() : nullptr };
                 raySettings.mAmbientOcclusionEnabled && sky && sky->IsEnabled() && sky->IsOcclusionEnabled() ) {
                // Honor the renderer's AO selection. Animated geometry resets progressive
                // history, so a sky light must not slip raw visibility samples into raster.
                raySettings.mUseCosineWeightedAoSampling = true;
                raySettings.mAoMaxDistance = sky->GetOcclusionDistance();
                raySettings.mAoSamplesPerFrame = sky->GetOcclusionSamplesPerFrame();
            }

            const auto denoiser{ GetFrameDenoiserSettings() };
            rayTracing->SetDenoiserSettings( denoiser );
            rayTracing->Prepare( scene, camera, raySettings, environment, environmentScale );
            state.mDenoiserModule.SetSettings( denoiser );
            state.mDenoiserModule.Prepare( scene, camera, *rayTracing );
        }

        PrepareSurfaceEnvironmentFrame( atmosphereChanged );
    }

    auto ForwardRenderer::PrepareAir( const core::f32 environmentScale ) -> void {
        auto &state{ *mState };
        const auto *scene{ mInputs.mWorld };
        const bool hasAtmosphere{ state.mAtmosModule.IsEnabled() };
        eastl::optional<core::float3> toSun{};

        if ( hasAtmosphere ) {
            toSun = core::float3{ state.mAtmosModule.GetData().mSunDirection };
        }
        else if ( const auto sun{ scene ? scene->FindSunLight() : eastl::nullopt } ) {
            toSun = sun->mDirection;
        }

        state.mAir.Prepare( AirInputs{
            .mWorld = scene,
            .mCamera = mInputs.mCamera,
            .mVolumes = &state.mVolumeModule,
            .mToSun = toSun,
            .mAmbientScale = environmentScale,
            .mHasHaze = hasAtmosphere && scene->GetAtmosphereSettings().mAerialPerspective,
            .mIsAtmosphere = hasAtmosphere,
            .mAveragesFrames = state.mKey.mTemporal,
            .mVolumesChanged = state.mVolumeModule.HasFogChanged(),
        } );
    }

    auto ForwardRenderer::PrepareSurfaceEnvironmentFrame( const bool atmosphereChanged ) -> void {
        auto &state{ *mState };
        const auto *scene{ mInputs.mWorld };
        const bool atmosphereEnabled{ state.mAtmosModule.IsEnabled() };

        if ( state.mKey.mCloudVolumes ) {
            state.mCloudsModule.SetSettings( mSettings.mClouds );
            state.mCloudsModule.Prepare( scene, mInputs.mCamera, atmosphereEnabled ? &state.mAtmosModule.GetData() : nullptr );
        }

        state.mGeometryShading.SetAtmosphereEnabled( atmosphereEnabled );

        if ( atmosphereEnabled ) {
            // The atmosphere owns image-based lighting until the source changes back:
            // never project an unrelated panorama over its generated cubemap.
            state.mGeometryShading.SetAmbientScale( mEnvironment.mIntensity );
            state.mGeometryShading.SetSkyboxPassesEnabled( *state.mFrameGraph, false );
            SetPassEnabled( *state.mFrameGraph, kPrefilterPass, atmosphereChanged );
            SetPassEnabled( *state.mFrameGraph, kIrradiancePass, atmosphereChanged );
        }
        else if ( atmosphereChanged ) {
            // Both sources share the filtered targets: restore the map after leaving the
            // atmosphere, even if its asset did not change.
            state.mSkyboxStateInitialized = false;
            SetSkyboxMaterial( state.mSkyboxMaterial );
        }
    }

    // Settings and output.

    auto ForwardRenderer::SetFlags( const SceneRendererFlags flags ) -> void {
        mFlags = flags;
    }

    auto ForwardRenderer::GetFlags() const -> SceneRendererFlags {
        return mFlags;
    }

    auto ForwardRenderer::GetType() const -> SceneRendererType {
        return SceneRendererType::eForwardPlus;
    }

    auto ForwardRenderer::SetQuality( const QualityDescription &quality ) -> void {
        auto settings{ mRequested };
        settings.mQuality = quality;
        ApplySettings( settings );
    }

    auto ForwardRenderer::GetQuality() const -> QualityDescription {
        return mRequested.mQuality;
    }

    auto ForwardRenderer::ApplySettings( SceneRenderSettings settings ) -> void {
        settings.Sanitize();

        if ( ShowsDebugOutput( settings.mView ) && !mFlags.Has( SceneRendererFlagsBits::EnableDebugInfo ) && settings.mView.mFinalImage != mRequested.mView.mFinalImage ) {
            MKT_CORE_LOGGER_INFO( "This view was made without debug outputs and shows the finished image." );
        }

        const bool rayTracing{ HasRayTracingPipelines() };
        settings.mRayTracing.mPathTracingEnabled &= rayTracing;
        settings.mQuality.mRayTracedShadows &= rayTracing;
        settings.mRayTracing.mReflectionsEnabled &= rayTracing;

        if ( !rayTracing && settings.mRayTracing.mIndirectLighting == IndirectLighting::eRayTraced ) {
            settings.mRayTracing.mIndirectLighting = IndirectLighting::eProbeVolumes;
        }

        settings.mRayTracing.mAmbientOcclusionEnabled &= rayTracing;

        // The highest supported sample count no greater than requested; support can have gaps.
        const auto maximum{ mDevice->GetMaxSceneMultisampling() };

        if ( core::as<core::u32>( settings.mQuality.mMultisampling ) > core::as<core::u32>( maximum ) ) {
            settings.mQuality.mMultisampling = maximum;
        }

        while ( settings.mQuality.mMultisampling != rhi::Multisampling::eMsaaX1 && !mDevice->SupportsSceneMultisampling( settings.mQuality.mMultisampling ) ) {
            settings.mQuality.mMultisampling = core::as<rhi::Multisampling>( core::as<core::u32>( settings.mQuality.mMultisampling ) - 1 );
        }

        // Choosing it again tries again.
        mHasDlaaFailed = mHasDlaaFailed && settings.mQuality.mAntiAliasing == mRequested.mQuality.mAntiAliasing;
        mRequested = settings;
    }

    auto ForwardRenderer::GetSettings() const -> SceneRenderSettings {
        return mRequested;
    }

    auto ForwardRenderer::GetFinalImage() -> rhi::TextureHandle {
        MKT_BEGIN_PROFILER();

        if ( !mHasSceneOutput || !mState->mFrameGraph || ( mState->mPathTracing && !mState->mPathTracing->IsReady() ) ) {
            return rhi::TextureHandle::CreateEmpty();
        }

        return mState->mPresentationModule.GetFinalImage( *mState->mFrameGraph );
    }

    auto ForwardRenderer::GetRenderResolution() const -> rhi::RenderResolution {
        return mState->mTargetResolution;
    }

    auto ForwardRenderer::IsPreparing() const -> bool {
        return mBuild.mCompilation.valid() || ( mIsStandingIn && !mBuild.mFailedKey );
    }

    auto ForwardRenderer::IsRenderAvailable() const -> bool {
        return mState->mFrameGraph != nullptr;
    }

    auto ForwardRenderer::ResetPathAccumulation() -> void {
        if ( mState->mPathTracing ) {
            mState->mPathTracing->ResetAccumulation();
            mState->mPathTracing->GetRayTracingModule().ForgetLastFrame();
        }

        ++mRequested.mDenoiser.mResetRevision;
    }

    auto ForwardRenderer::InvalidateSceneOutput() -> void {
        mHasSceneOutput = false;
        CancelPick();
        ResetPathAccumulation();

        if ( mState->mRayTracingPass ) {
            mState->mRayTracingPass->ResetAccumulation();
            mState->mRayTracingPass->ForgetLastFrame();
        }
    }

    // IScenePicking.

    auto ForwardRenderer::GetPicking() -> IScenePicking * {
        return mState && mState->mKey.mFlags.Has( SceneRendererFlagsBits::EnablePicking ) ? this : nullptr;
    }

    auto ForwardRenderer::RequestPick( const ReadPixelViewportInfo &viewport, eastl::span<const core::u64> behind ) -> bool {
        return mHasSceneOutput && mState->mFrameGraph && mState->mFrameGraph->IsPassPresent( kSelectionPass ) &&
               mLastRenderedScene && mState->mMousePickingModule.RequestPixel( viewport, behind );
    }

    auto ForwardRenderer::GetPickResult() -> eastl::optional<core::u32> {
        return mState->mMousePickingModule.GetPickResult();
    }

    auto ForwardRenderer::CancelPick() -> void {
        mState->mMousePickingModule.CancelPendingPick();
    }

    auto ForwardRenderer::ReadSelectionRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32> {
        return mState->mMousePickingModule.ReadRectangle( first, last );
    }

    // ISceneDiagnostics.

    auto ForwardRenderer::GetStatistics() const -> FrameGraphStatistics {
        return mState->mFrameGraph ? mState->mFrameGraph->GetStatistics() : FrameGraphStatistics{};
    }

    auto ForwardRenderer::GetShadowDiagnostics() const -> const ShadowDiagnostics & {
        return mState->mShadowMapping.GetDiagnostics();
    }

    auto ForwardRenderer::GetDecalDiagnostics() const -> DecalDiagnostics {
        return mState->mDecalModule.GetDiagnostics();
    }

    auto ForwardRenderer::GetLightGridStatistics() const -> ClusterListStatistics {
        return mState->mRenderPrepass.GetLightStatistics();
    }

    auto ForwardRenderer::GetClusterStatistics() const -> VirtualGeometryStatistics {
        const auto *view{ mState && mState->mFrameGraph ? mState->mFrameGraph->GetBlackboard().TryGet<GeometryViewInfo>() : nullptr };
        return view && view->mClusters ? view->mClusters->GetWorldStatistics() : VirtualGeometryStatistics{};
    }

    auto ForwardRenderer::GetSurfaceStatistics() const -> SurfaceStatistics {
        return mState->mSurfaces.GetStatistics();
    }

    auto ForwardRenderer::GetSharedMaterialCount() const -> core::usize {
        return mState->mGeometryManagement.GetSharedMaterialCount();
    }

    auto ForwardRenderer::GetPhysicsDebugLineCount() const -> core::u32 {
        return mState->mDebugOverlayModule.GetPhysicsLineCount();
    }

    auto ForwardRenderer::GetDroppedPhysicsDebugLineCount() const -> core::usize {
        return mState->mDebugOverlayModule.GetDroppedPhysicsLineCount();
    }

    auto ForwardRenderer::GetPathSampleCount() const -> core::u32 {
        return mState->mPathTracing ? mState->mPathTracing->GetSampleCount() : 0u;
    }

    auto ForwardRenderer::IsDenoiserActive() const -> bool {
        return mState->mDenoiserModule.IsActive();
    }

    auto ForwardRenderer::GetPathShaderState() const -> PathShaderState {
        if ( mBuild.mCompilation.valid() && mBuild.mState && mBuild.mState->mKey.UsesRays() ) {
            return PathShaderState::eBuilding;
        }

        if ( mIsStandingIn ) {
            return mBuild.mFailedKey ? PathShaderState::eFailed : PathShaderState::eBuilding;
        }

        return mState->mKey.UsesRays() && mState->mKey.mPathFeatures != kPathFeaturesAll ? PathShaderState::eSpecialized : PathShaderState::eUniversal;
    }

    auto ForwardRenderer::GetRenderStateError() const -> const eastl::string & {
        return mRenderStateError;
    }

    auto ForwardRenderer::GetRayTracingError() const -> const eastl::string & {
        static const eastl::string empty{};

        if ( const auto &error{ mState->mDenoiserModule.GetError() }; !error.empty() ) {
            return error;
        }

        if ( mState->mPathTracing ) {
            return mState->mPathTracing->GetError();
        }

        return mState->mRayTracingPass ? mState->mRayTracingPass->GetError() : empty;
    }

    auto ForwardRenderer::GetTraceDimensions() const -> core::uint2 {
        return mState->mTraceDimensions;
    }

    auto ForwardRenderer::GetMeteredEv() const -> eastl::optional<core::f32> {
        const auto *data{ mState && mState->mFrameGraph ? mState->mFrameGraph->GetBlackboard().TryGet<PostProcessModuleInfo>() : nullptr };
        return data ? data->mMeteredEv : eastl::nullopt;
    }

    auto ForwardRenderer::GetLightMeterReading() const -> eastl::optional<LightMeterReading> {
        return mState && mState->mFrameGraph ? mState->mLightMeter.GetReading( *mState->mFrameGraph ) : eastl::nullopt;
    }

    auto ForwardRenderer::GetFocus() const -> eastl::optional<FocusReading> {
        if ( !mState || !mState->mFrameGraph || !mState->mKey.mDepthOfField ) {
            return {};
        }

        return mState->mDepthOfFieldModule.GetReading();
    }

    auto ForwardRenderer::GetStatisticsRows() const -> eastl::vector<InfoOverlayRow> {
        if ( !mState || !mState->mFrameGraph ) {
            return {};
        }

        return mState->mOverlayModule.BuildInfoRows( *mState->mFrameGraph );
    }

    // ISceneCapture.

    auto ForwardRenderer::GetCapture() -> ISceneCapture * {
        return mState && mState->mKey.mFlags.Has( SceneRendererFlagsBits::EnableCaptures ) ? this : nullptr;
    }

    auto ForwardRenderer::RequestCapture( const CaptureRequest &request ) -> bool {
        if ( !mCapture.mFile.IsEmpty() ) {
            return false;
        }

        mCapture = request;
        return true;
    }

    auto ForwardRenderer::RequestReferenceCapture() -> bool {
        if ( mReferenceCaptureRequested ) {
            return false;
        }

        mReferenceCaptureRequested = true;
        return true;
    }

    auto ForwardRenderer::TakeReferenceCapture() -> eastl::optional<ReferenceImage> {
        return mState ? mState->mReferenceCapture.Take() : eastl::optional<ReferenceImage>{};
    }

    // IGraphInspection.

    auto ForwardRenderer::GetNodeControl() const -> const FGNodeControl & {
        static const FGNodeControl empty{};
        return mState->mFrameGraph ? mState->mFrameGraph->GetNodeControl() : empty;
    }

    auto ForwardRenderer::GetPassStatistics() const -> const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> & {
        static const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> empty{};
        return mState->mFrameGraph ? mState->mFrameGraph->GetStatisticsManager().GetStatistics() : empty;
    }

    auto ForwardRenderer::GetGpuView() const -> core::u32 {
        return mGpuView;
    }
}// namespace mikoto::renderer
