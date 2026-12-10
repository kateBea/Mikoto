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
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/ForwardRenderer.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::material;
    using namespace mikoto::renderer::rhi;

    MKT_NODISCARD static auto SameRenderGraphSettings( const SceneRenderSettings &a, const SceneRenderSettings &b ) -> bool {
        const auto usesDenoiser{ []( const SceneRenderSettings &value ) {
            return value.mDenoiser.mEnabled && ( value.mRayTracing.mPathTracingEnabled ||
                                                   value.mRayTracing.mGlobalIlluminationEnabled || value.mRayTracing.mReflectionsEnabled );
        } };

        const auto usesGuides{ []( const SceneRenderSettings &value ) {
            return value.mDenoiser.mReconstructionGuides || ( value.mDenoiser.mEnabled &&
                value.mDenoiser.mBackend == DenoiserBackend::eDlss && value.mRayTracing.mPathTracingEnabled );
        } };

        return a.mRayTracing.mPathTracingEnabled == b.mRayTracing.mPathTracingEnabled &&
               a.mDenoiser.mEnabled == b.mDenoiser.mEnabled && a.mDenoiser.mBackend == b.mDenoiser.mBackend &&
               ( a.mDenoiser.mBackend != DenoiserBackend::eNrd || a.mDenoiser.mType == b.mDenoiser.mType ) &&
               ( a.mDenoiser.mBackend != DenoiserBackend::eOidn || a.mDenoiser.mOidnQuality == b.mDenoiser.mOidnQuality ) &&
               ( a.mDenoiser.mBackend != DenoiserBackend::eDlss ||
                   ( a.mDenoiser.mDlssInputResolution == b.mDenoiser.mDlssInputResolution && a.mDenoiser.mDlssPreset == b.mDenoiser.mDlssPreset ) ) &&
               usesGuides( a ) == usesGuides( b ) &&
               usesDenoiser( a ) == usesDenoiser( b ) &&
               a.mScreenSpaceReflections.mEnabled == b.mScreenSpaceReflections.mEnabled &&
               a.mScreenSpaceReflections.mHalfResolution == b.mScreenSpaceReflections.mHalfResolution &&
               a.mClouds.mHalfResolution == b.mClouds.mHalfResolution &&
               a.mClouds.mFieldResolution == b.mClouds.mFieldResolution &&
               a.mShadowQuality == b.mShadowQuality && a.mCascadedShadowsEnabled == b.mCascadedShadowsEnabled &&
               a.mResolution == b.mResolution && a.mMultisampling == b.mMultisampling &&
               a.mOcclusionCullingEnabled == b.mOcclusionCullingEnabled &&
               a.mGtao.mEnabled == b.mGtao.mEnabled &&
               a.mGtao.mDenoisePasses == b.mGtao.mDenoisePasses;
    }

    ForwardRenderer::ForwardRenderer( const SceneRendererCreateInfo &createInfo )
        : mDevice{ createInfo.mDevice },
          mTargetResolution{ createInfo.mResolution },
          mViewportConvention{ createInfo.mViewportConvention },
          mState{ eastl::make_shared<WorldViewState>( createInfo.mResolution ) } {
        mSettings.mResolution = createInfo.mResolution;
        mSettings.mMultisampling = createInfo.mMultisampling;

        ApplySettings( mSettings );

        mState = eastl::make_shared<WorldViewState>( mTargetResolution );
        mRebuildPending = false;
    }

    auto ForwardRenderer::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        RegisterRenderState();
        mState->mFrameGraph->Compile();
        CompleteRenderState();

        const auto dimensions{ GetRequestedTraceDimensions() };
        mRebuildPending = !dimensions || *dimensions != mState->mTraceDimensions;
    }

    auto ForwardRenderer::RegisterRenderState() -> void {
        MKT_BEGIN_PROFILER();

        const bool rayTracingPipelines{
            mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
            mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines )
        };

        ConfigureRenderState();

        // Mesh draw registration captures geometry references. Bind each new
        // state's consumers before registration, including asynchronous rebuilds.
        BindGeometryManagers();
        mState->mDebugPasses.SetMeshletDebugViewEnabled(
            mFinalImageType == FinalImageType::eMeshlets || mFinalImageType == FinalImageType::eMeshletsIndexed,
            mFinalImageType == FinalImageType::eMeshlets );
        mState->mGeometryManagement.SetMeshletViewEnabled(
            mFinalImageType == FinalImageType::eMeshlets || mFinalImageType == FinalImageType::eMeshletsIndexed );
        mState->mVideoModule.RegisterPasses( *mState->mFrameGraph );
        mState->mVolumeModule.RegisterUpload( *mState->mFrameGraph );

        // Static procedural textures: generate and export once per graph lifetime.
        mState->mRenderPrepass.RegisterPerlinNoise( *mState->mFrameGraph );
        mState->mRenderPrepass.RegisterFractalBrownianMotion( *mState->mFrameGraph );

        if ( mState->mPathMode ) {
            RegisterPathTracingPasses();
        }
        else {
            RegisterRasterPasses();
        }

        mState->mVideoModule.RegisterMaterialConsumers( *mState->mFrameGraph );
        mState->mDebugPasses.RegisterInfoOverlayPass( *mState->mFrameGraph );
        mState->mPresentationModule.RegisterTransition( *mState->mFrameGraph, rayTracingPipelines );
    }

    auto ForwardRenderer::CompleteRenderState() -> void {

        ConfigureSharedExecutionPolicies();
        mState->mPresentationModule.SetFinalImageTarget( mFinalImageType );
        mState->mDebugPasses.SetOverdrawDebugViewEnabled( mFinalImageType == FinalImageType::eOverdraw );
        mState->mDebugOverlayModule.SetPostProcessVolumeDebugEnabled( mFinalImageType == FinalImageType::ePostProcessVolumes );
        mState->mDebugPasses.SetMeshletDebugViewEnabled(
            mFinalImageType == FinalImageType::eMeshlets || mFinalImageType == FinalImageType::eMeshletsIndexed,
            mFinalImageType == FinalImageType::eMeshlets );
        SetEnablePolygonComplexity( mPolygonComplexity );
    }

    auto ForwardRenderer::ConfigureRenderState() -> void {

        const bool rayTracingPipelines{
            mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
            mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines )
        };

        mShaderLibrary = asset::AssetRegistryService::Get()->GetShaderLibrary();

        // Settings retained by this graph, including rebuild rollback state.
        mState->mMultisampling = mSettings.mMultisampling;
        mState->mShadowQuality = mSettings.mShadowQuality;
        mState->mCascadedShadowsEnabled = mSettings.mCascadedShadowsEnabled;
        mState->mDenoiserSettings = mSettings.mDenoiser;
        mState->mGtaoGraphSettings = mSettings.mGtao;
        mState->mSsaoGraphEnabled = mSettings.mSsaoEnabled;
        mState->mPostEffectsPasses.SetGtaoSettings( mSettings.mGtao );
        mState->mPathMode = mSettings.mRayTracing.mPathTracingEnabled && rayTracingPipelines;
        // Path tracing now bakes the same foliage pose into its acceleration geometry.
        mState->mGeometryManagement.SetFoliageWindEnabled( true );
        // Camera occlusion trims raster draw streams, never the tracing/shadow geometry.
        mState->mGeometryManagement.SetOcclusionCullingEnabled( mSettings.mOcclusionCullingEnabled && !mState->mPathMode );
        mState->mSkyboxStateInitialized = false;
        auto denoiser{ mSettings.mDenoiser };
        denoiser.mValidation = mFinalImageType == FinalImageType::eDenoiserValidation;
        denoiser.mEnabled &= mSettings.mRayTracing.mPathTracingEnabled || mSettings.mRayTracing.mGlobalIlluminationEnabled || mSettings.mRayTracing.mReflectionsEnabled;
        mState->mDenoiserModule.SetSettings( denoiser );
        mState->mPathTracing.GetRayTracingModule().SetDenoiserSettings( denoiser );
        mState->mRayTracingPass.SetDenoiserSettings( denoiser );

        // Shadow resources and editor selection appearance.
        mState->mShadowMapping.SetShadowMapsQuality( mSettings.mShadowQuality );
        mState->mShadowMapping.SetCascadedShadowsEnabled( mSettings.mCascadedShadowsEnabled );
        mState->mShadowMapping.SetShadowMappDistance( mSettings.mShadowDistance );
        SetOutlineStyle( mSettings.mSelectionOutlineColor, mSettings.mSelectionOutlineWidth );

        mState->mShadowMapping.SetSoftShadowsEnabled( mSettings.mSoftShadowsEnabled );

        // Hybrid overlays attach the viewport's single-sample depth even when
        // raster geometry MSAA is configured. Do not inherit raster sample counts.
        mState->mGeometryShading.SetMultisampling( mState->mPathMode ? rhi::Multisampling::eMsaaX1 : mSettings.mMultisampling );
        mState->mGeometryShading.SetEnvironmentAllocated( mEnvironmentAllocated );

        mState->mFrameGraph = FrameGraph::Create( mDevice, mShaderLibrary );
    }

    auto ForwardRenderer::RegisterPathTracingPasses() -> void {
        MKT_BEGIN_PROFILER();

        // Geometry/depth remain at viewport resolution for picking, diagnostics
        // and hybrid overlays; only the transport/denoiser use trace dimensions.
        mState->mWeatherModule.RegisterWindSimulation( *mState->mFrameGraph );
        mState->mCameraPass.RegisterCameraSetupPass( *mState->mFrameGraph );
        mState->mGeometryManagement.RegisterGeometryFilterPass( *mState->mFrameGraph );
        mState->mGeometryManagement.RegisterSceneUploadPass( *mState->mFrameGraph );
        mState->mGeometryManagement.RegisterSkinningPass( *mState->mFrameGraph );
        mState->mGeometryManagement.RegisterFrustumCullPass( *mState->mFrameGraph );
        mState->mRenderPrepass.RegisterAabb( *mState->mFrameGraph );
        mState->mRenderPrepass.RegisterLightCulling( *mState->mFrameGraph );
        mState->mRenderPrepass.RegisterDepthPrepass( *mState->mFrameGraph );
        mState->mRenderPrepass.RegisterGBuffer( *mState->mFrameGraph );
        mState->mTerrainGenerationModule.RegisterTerrainGeneration( *mState->mFrameGraph );
        
        if ( mCloudVolumeCapacity ) {
            // Only the cloud lighting/model products are needed by grass. The
            // camera still sees the traced volumes, so do not raster-composite
            // the clouds over them a second time.
            mState->mCloudsModule.SetSettings( mSettings.mClouds );
            mState->mCloudsModule.RegisterResources( *mState->mFrameGraph, mCloudVolumeCapacity );
            mState->mCloudsModule.RegisterModelPasses( *mState->mFrameGraph );
        }

        mState->mTerrainGenerationModule.RegisterGrassPreparation( *mState->mFrameGraph );
        mState->mMousePickingModule.RegisterSelectionBuffer( *mState->mFrameGraph );

        // Raster-lit terrain/grass use the same lights, shadows and sky as the
        // traced scene, without putting millions of procedural blades in the TLAS.
        mState->mAtmosModule.RegisterParameterUpload( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterTransmittance( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterMultipleScattering( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterSkyView( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterEnvironment( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterBrdfLut( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterSkyboxGeometryUpload( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterSkyboxProjection( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterSkyboxMipmaps( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterPrefilter( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterIrradiance( *mState->mFrameGraph );
        mState->mShadowMapping.RegisterUploadPass( *mState->mFrameGraph );
        mState->mShadowMapping.RegisterShadowMaps( *mState->mFrameGraph );
        mState->mTerrainGenerationModule.RegisterGrassShadows( *mState->mFrameGraph );
        mState->mShadowMapping.RegisterDirectionalVisibility( *mState->mFrameGraph, mTargetResolution );
        if ( mCloudVolumeCapacity ) {
            mState->mCloudsModule.RegisterMeshLighting( *mState->mFrameGraph );
            mState->mCloudsModule.RegisterLightingPasses( *mState->mFrameGraph );
        }

        mState->mParticleSimulation.SetGpuSimulationEnabled( mGpuParticlesAllocated );
        mState->mParticleSimulation.RegisterSimulationPasses( *mState->mFrameGraph );

        auto &pathTracing{ mState->mPathTracing.GetRayTracingModule() };
        pathTracing.RegisterUploadPass( *mState->mFrameGraph );
        pathTracing.RegisterBuildPass( *mState->mFrameGraph );
        pathTracing.RegisterFramePass( *mState->mFrameGraph );
        pathTracing.RegisterTracePass( *mState->mFrameGraph, true, true );
        pathTracing.RegisterHistoryPass( *mState->mFrameGraph );
        mState->mDenoiserModule.RegisterPasses( *mState->mFrameGraph, mDevice, true );

        // Shared surface passes draw into a disposable HDR composite, never into
        // the progressive reference or denoiser history. Bloom/exposure therefore
        // see grass/text/particles while temporal filtering sees only traced light.
        mState->mPathTracing.RegisterSceneComposite( *mState->mFrameGraph, mState->mDenoiserModule.GetOutput(), mTargetResolution );
        mState->mTerrainGenerationModule.RegisterTerrainRendering( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterContours( *mState->mFrameGraph, false );
        mState->mTextRendering.RegisterTextRender( *mState->mFrameGraph );

        // Water needs linear scene radiance/depth for object reflections and
        // water-to-air refraction. Composite before tone mapping, outside the
        // tracer/denoiser histories, just like the other raster-lit overlays.
        mState->mWaterSimulation.GetRefraction().RegisterPasses( *mState->mFrameGraph,
            mState->mGeometryShading, mState->mTerrainGenerationModule, mState->mGeometryManagement, mWaterRefractionCapacity );
        mState->mWaterSimulation.RegisterWaterSimulation( *mState->mFrameGraph, true );
        mState->mParticleSimulation.RegisterRenderPass( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterWireframe( *mState->mFrameGraph );
        mState->mPostEffectsPasses.RegisterPostProcess( *mState->mFrameGraph,
            material::PostProcessStage::eBeforeToneMapping,
            mState->mFrameGraph->GetData<PathTracingInfo>().mSceneColor );
        mState->mPostEffectsPasses.RegisterBloom( *mState->mFrameGraph,
            mState->mFrameGraph->GetData<PostProcessModuleInfo>().mBeforeToneMapping.mColorImage );
        mState->mPostEffectsPasses.RegisterEyeAdaptationPass( *mState->mFrameGraph,
            mState->mFrameGraph->GetData<PathTracingInfo>().mSceneColor );
        mState->mTonemapModule.RegisterTonemapPass( *mState->mFrameGraph );
        mState->mPostEffectsPasses.RegisterInfiniteGrid( *mState->mFrameGraph );
        mState->mDisplayEffectsModule.RegisterChromaticAberration( *mState->mFrameGraph );
        mState->mDisplayEffectsModule.RegisterVignetteShapeRenderPass( *mState->mFrameGraph );
        mState->mDisplayEffectsModule.RegisterVignetteShapeCompositePass( *mState->mFrameGraph );
        mState->mPostEffectsPasses.RegisterPostProcess( *mState->mFrameGraph, material::PostProcessStage::eAfterToneMapping );
        mState->mFrameGraph->GetOrCreate<PathTracingInfo>().mOutput =
            mState->mFrameGraph->GetData<PostProcessModuleInfo>().mAfterToneMapping.mColorImage;

        mState->mOutlineModule.RegisterHighlightFilter( *mState->mFrameGraph );
        mState->mOutlineModule.RegisterInteriorMask( *mState->mFrameGraph, rhi::Multisampling::eMsaaX1 );
        mState->mOutlineModule.RegisterSilhouette( *mState->mFrameGraph, rhi::Multisampling::eMsaaX1 );
        mState->mOutlineModule.RegisterSeedInit( *mState->mFrameGraph );
        mState->mOutlineModule.RegisterJumpFlood( *mState->mFrameGraph );
        mState->mOutlineModule.RegisterOutline( *mState->mFrameGraph, rhi::Multisampling::eMsaaX1 );

        // Use normal output selection, so wireframe/G-buffer/depth previews can
        // replace the beauty image just as in raster. Screen text and GUI remain
        // overlays on whichever attachment the user selects.
        mState->mDebugPasses.RegisterOverdrawDebugView( *mState->mFrameGraph );
        mState->mDebugPasses.RegisterMeshletDebugView( *mState->mFrameGraph );
        mState->mPresentationModule.RegisterFullQuadRender( *mState->mFrameGraph );
        mState->mOutlineModule.RegisterComposite( *mState->mFrameGraph );
        mState->mGuiModule.RegisterUploadPass( *mState->mFrameGraph );
        mState->mGuiModule.RegisterRenderPass( *mState->mFrameGraph );
        mState->mTextRendering.RegisterScreenPass( *mState->mFrameGraph );
        mState->mDebugOverlayModule.RegisterPhysicsDebugger( *mState->mFrameGraph );
        mState->mDebugOverlayModule.RegisterSceneVolumes( *mState->mFrameGraph );
        mState->mDebugPasses.RegisterArmaturePass( *mState->mFrameGraph );
    }

    auto ForwardRenderer::RegisterRasterPasses() -> void {
        MKT_BEGIN_PROFILER();

        const bool rayTracingPipelines{
            mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
            mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines )
        };

        mState->mWeatherModule.RegisterWindSimulation( *mState->mFrameGraph );
        
        // Cloud sunlight queries the generated terrain independently of CSMs.
        mState->mTerrainGenerationModule.RegisterTerrainGeneration( *mState->mFrameGraph );

        // Cloud light grids precede surface lighting; view reconstruction is
        // registered after the last opaque/fog resolve so MSAA cannot erase it.
        if ( mCloudVolumeCapacity ) {
            mState->mCloudsModule.SetSettings( mSettings.mClouds );
            mState->mCloudsModule.RegisterResources( *mState->mFrameGraph, mCloudVolumeCapacity );
            mState->mCloudsModule.RegisterModelPasses( *mState->mFrameGraph );
        }

        // Material previews and diagnostic targets.
        mState->mDebugPasses.RegisterTrianglePass( *mState->mFrameGraph );
        mState->mDebugPasses.RegisterTexturePass( *mState->mFrameGraph );
        mState->mDebugPasses.RegisterSimpleComputePass( *mState->mFrameGraph );

        // Camera, geometry, simulation, depth, shadows, and picking.
        mState->mCameraPass.RegisterCameraSetupPass( *mState->mFrameGraph );
        mState->mGeometryManagement.RegisterGeometryFilterPass( *mState->mFrameGraph );
        mState->mGeometryManagement.RegisterSceneUploadPass( *mState->mFrameGraph );
        mState->mGeometryManagement.RegisterSkinningPass( *mState->mFrameGraph );
        mState->mGeometryManagement.RegisterFrustumCullPass( *mState->mFrameGraph );
        mState->mRenderPrepass.RegisterAabb( *mState->mFrameGraph );
        mState->mRenderPrepass.RegisterLightCulling( *mState->mFrameGraph );
        mState->mRenderPrepass.RegisterDepthPrepass( *mState->mFrameGraph );
        mState->mGeometryManagement.RegisterOcclusionCullPass( *mState->mFrameGraph, mTargetResolution );
        mState->mRenderPrepass.RegisterGBuffer( *mState->mFrameGraph );

        // Terrain/blade depth precedes shadows and lighting; colour stays in
        // the later HDR pass. This also gives Hi-Z the actual terrain surface.
        mState->mTerrainGenerationModule.RegisterGrassPreparation( *mState->mFrameGraph );
        mState->mShadowMapping.RegisterUploadPass( *mState->mFrameGraph );
        mState->mShadowMapping.RegisterShadowMaps( *mState->mFrameGraph );
        mState->mTerrainGenerationModule.RegisterGrassShadows( *mState->mFrameGraph );
        mState->mShadowMapping.RegisterDirectionalVisibility( *mState->mFrameGraph, mTargetResolution );
        if ( mCloudVolumeCapacity ) {
            mState->mCloudsModule.RegisterMeshLighting( *mState->mFrameGraph );
            mState->mCloudsModule.RegisterLightingPasses( *mState->mFrameGraph );
        }


        mState->mParticleSimulation.SetGpuSimulationEnabled( mGpuParticlesAllocated );

        mState->mParticleSimulation.RegisterSimulationPasses( *mState->mFrameGraph );

        mState->mMousePickingModule.RegisterSelectionBuffer( *mState->mFrameGraph );

        // Highlighted geometry owns its mask and distances, independently of picking.
        mState->mOutlineModule.RegisterHighlightFilter( *mState->mFrameGraph );
        mState->mOutlineModule.RegisterInteriorMask( *mState->mFrameGraph, mSettings.mMultisampling );
        mState->mOutlineModule.RegisterSilhouette( *mState->mFrameGraph, mSettings.mMultisampling );
        mState->mOutlineModule.RegisterSeedInit( *mState->mFrameGraph );
        mState->mOutlineModule.RegisterJumpFlood( *mState->mFrameGraph );

        // Screen-space AO consumes the resolved G-buffer before PBR. Both
        // algorithms publish one visibility texture; RT AO can replace it in
        // the existing hybrid consumer. Full path tracing registers neither.
        if ( mSettings.mGtao.mEnabled ) {
            mState->mPostEffectsPasses.RegisterGtao( *mState->mFrameGraph );
        }
        else {
            mState->mPostEffectsPasses.RegisterSsao( *mState->mFrameGraph );
        }
        mState->mAtmosModule.RegisterParameterUpload( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterTransmittance( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterMultipleScattering( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterSkyView( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterEnvironment( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterAerialPerspective( *mState->mFrameGraph );

        if ( rayTracingPipelines ) {
            mState->mRayTracingPass.RegisterUploadPass( *mState->mFrameGraph );
            mState->mRayTracingPass.RegisterBuildPass( *mState->mFrameGraph );
            mState->mRayTracingPass.RegisterFramePass( *mState->mFrameGraph );
            mState->mRayTracingPass.RegisterTracePass( *mState->mFrameGraph );
            mState->mRayTracingPass.RegisterHistoryPass( *mState->mFrameGraph );
            mState->mDenoiserModule.RegisterPasses( *mState->mFrameGraph, mDevice, false );
        }

        // Opaque lighting and material effects.
        mState->mGeometryShading.RegisterSkyboxGeometryUpload( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterBrdfLut( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterSkyboxProjection( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterSkyboxMipmaps( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterPrefilter( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterIrradiance( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterSkyboxRender( *mState->mFrameGraph );
        if ( mSettings.mScreenSpaceReflections.mEnabled ) {
            mState->mIndirectIlluminationModule.SetSettings( mSettings.mScreenSpaceReflections );
            mState->mIndirectIlluminationModule.RegisterSurfaceTargets( *mState->mFrameGraph, mSettings.mMultisampling );
        }
        mState->mGeometryShading.RegisterShading( *mState->mFrameGraph );

        if ( mSubsurfaceAllocated ) {
            mState->mGeometryShading.RegisterSubsurfaceLighting( *mState->mFrameGraph );
            mState->mSubsurfaceScattering.RegisterBlurPass( *mState->mFrameGraph, 0, mTargetResolution );
            mState->mSubsurfaceScattering.RegisterBlurPass( *mState->mFrameGraph, 1, mTargetResolution );
            mState->mSubsurfaceScattering.RegisterCompositePass( *mState->mFrameGraph,
                mTargetResolution, mSettings.mMultisampling );
            mState->mSubsurfaceScattering.RegisterStorePass( *mState->mFrameGraph, mTargetResolution, mSettings.mMultisampling );
        }

        if ( !mSettings.mRayTracing.mPathTracingEnabled ) {
            mState->mGeometryShading.RegisterContours( *mState->mFrameGraph );
        }

        if ( mSettings.mMultisampling != renderer::rhi::Multisampling::eMsaaX1 && !mFogAllocated ) {
            mState->mGeometryShading.RegisterTransparentPass( *mState->mFrameGraph );
        }

        mState->mOutlineModule.RegisterOutline( *mState->mFrameGraph, mSettings.mMultisampling );
        mState->mGeometryShading.RegisterResolve( *mState->mFrameGraph );

        // Composite atmosphere, world text, and HDR post effects.
        mState->mTerrainGenerationModule.RegisterTerrainRendering( *mState->mFrameGraph );
        mState->mGeometryShading.RegisterWireframe( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterSceneCopy( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterComposite( *mState->mFrameGraph );
        mState->mAtmosModule.RegisterSun( *mState->mFrameGraph );

        if ( mFogAllocated ) {
            mState->mVolumeModule.RegisterFog( *mState->mFrameGraph );
            if ( mSettings.mMultisampling != renderer::rhi::Multisampling::eMsaaX1 ) {
                mState->mVolumeModule.RegisterFogMultisample( *mState->mFrameGraph, mSettings.mMultisampling );
                mState->mGeometryShading.RegisterTransparentPass( *mState->mFrameGraph );
                mState->mGeometryShading.RegisterResolve( *mState->mFrameGraph, true );
            }
        }

        if ( mCloudVolumeCapacity ) {
            mState->mCloudsModule.RegisterViewPasses( *mState->mFrameGraph );
        }

        // The fog/MSAA branch can resolve the opaque target again. Trace only
        // after its final resolve so a later resolve cannot overwrite reflections.
        if ( mSettings.mScreenSpaceReflections.mEnabled ) {
            mState->mIndirectIlluminationModule.RegisterPasses( *mState->mFrameGraph, mSettings.mMultisampling );
        }

        mState->mTextRendering.RegisterTextRender( *mState->mFrameGraph );
        mState->mWaterSimulation.GetRefraction().RegisterPasses( *mState->mFrameGraph,
            mState->mGeometryShading, mState->mTerrainGenerationModule, mState->mGeometryManagement, mWaterRefractionCapacity );
        mState->mWaterSimulation.RegisterWaterSimulation( *mState->mFrameGraph, true );

        // Glass composites over opaque geometry and world text before tone mapping.
        if ( mSettings.mMultisampling == renderer::rhi::Multisampling::eMsaaX1 ) {
            mState->mGeometryShading.RegisterTransparentPass( *mState->mFrameGraph );
        }

        // Particles and camera effects finish the scene before editor presentation.
        mState->mParticleSimulation.RegisterRenderPass( *mState->mFrameGraph );
        mState->mDisplayEffectsModule.RegisterDepthOfField( *mState->mFrameGraph );
        mState->mTonemapModule.RegisterColorGradientPass( *mState->mFrameGraph );

        mState->mPostEffectsPasses.RegisterPostProcess( *mState->mFrameGraph, material::PostProcessStage::eBeforeToneMapping );
        mState->mPostEffectsPasses.RegisterBloom( *mState->mFrameGraph,
            mState->mFrameGraph->GetData<PrepassModuleInfo>().mGBufferEmissiveTarget,
            mState->mFrameGraph->GetData<PostProcessModuleInfo>().mBeforeToneMapping.mColorImage );
        mState->mPostEffectsPasses.RegisterEyeAdaptationPass( *mState->mFrameGraph,
            mState->mFrameGraph->GetData<DisplayEffectsModuleInfo>().mDepthOfFieldColor );
        mState->mTonemapModule.RegisterTonemapPass( *mState->mFrameGraph );

        mState->mPostEffectsPasses.RegisterInfiniteGrid( *mState->mFrameGraph );
        mState->mDisplayEffectsModule.RegisterLensDirtPass( *mState->mFrameGraph );
        mState->mDisplayEffectsModule.RegisterLensFlarePass( *mState->mFrameGraph );
        mState->mDisplayEffectsModule.RegisterChromaticAberration( *mState->mFrameGraph );
        mState->mDisplayEffectsModule.RegisterVignetteShapeRenderPass( *mState->mFrameGraph );
        mState->mDisplayEffectsModule.RegisterVignetteShapeCompositePass( *mState->mFrameGraph );

        // Display-space material effects finish the image after camera compositing.
        mState->mPostEffectsPasses.RegisterPostProcess( *mState->mFrameGraph, material::PostProcessStage::eAfterToneMapping );

        // Shared image-copy helpers.
        mState->mHelperModule.RegisterImageBlitPass( *mState->mFrameGraph );

        // Final output, editor overlays, screen text, and presentation.
        mState->mDebugPasses.RegisterOverdrawDebugView( *mState->mFrameGraph );
        mState->mDebugPasses.RegisterMeshletDebugView( *mState->mFrameGraph );
        mState->mPresentationModule.RegisterFullQuadRender( *mState->mFrameGraph );
        mState->mOutlineModule.RegisterComposite( *mState->mFrameGraph );
        mState->mDebugOverlayModule.RegisterPhysicsDebugger( *mState->mFrameGraph );
        mState->mDebugOverlayModule.RegisterSceneVolumes( *mState->mFrameGraph );
        mState->mDebugPasses.RegisterArmaturePass( *mState->mFrameGraph );
        mState->mGuiModule.RegisterUploadPass( *mState->mFrameGraph );
        mState->mGuiModule.RegisterRenderPass( *mState->mFrameGraph );
        mState->mTextRendering.RegisterScreenPass( *mState->mFrameGraph );
    }

    auto ForwardRenderer::BindGeometryManagers() -> void {
        MKT_BEGIN_PROFILER();

        // Bind consumers that need CPU geometry metadata in addition to graph resources.
        mState->mRenderPrepass.SetGeometryManager( mState->mGeometryManagement );
        mState->mOutlineModule.SetGeometryManager( mState->mGeometryManagement );
        mState->mDebugPasses.SetGeometryManager( mState->mGeometryManagement );
        mState->mDebugOverlayModule.SetGeometryManager( mState->mGeometryManagement );

        // Raster-lit overlays also consume the GPU scene in path-tracing mode.
        mState->mGuiModule.SetGeometryManager( mState->mGeometryManagement );
        mState->mShadowMapping.SetGeometryManager( mState->mGeometryManagement );
        mState->mCloudsModule.SetGeometryManager( mState->mGeometryManagement );
        mState->mGeometryShading.SetGeometryManager( mState->mGeometryManagement );
        mState->mDisplayEffectsModule.SetGeometryManager( mState->mGeometryManagement );
    }

    auto ForwardRenderer::ConfigureSharedExecutionPolicies() -> void {
        MKT_BEGIN_PROFILER();

        // The BRDF lookup is static; environment products refresh when their source changes.
        mState->mFrameGraph->SetExecutionPolicy( "BRDFLut", FGExecutionPolicy::eOnce );

        // TODO: Project has a compute shader fallback not used yet.
        mState->mFrameGraph->SetExecutionPolicy( "PrefilterPass", FGExecutionPolicy::eOnWake );
        mState->mFrameGraph->SetExecutionPolicy( "IrradiancePass", FGExecutionPolicy::eOnWake );
        mState->mFrameGraph->SetExecutionPolicy( "SkyboxProjection", FGExecutionPolicy::eOnWake );
        mState->mFrameGraph->SetExecutionPolicy( "SkyboxProjection_Graphics", FGExecutionPolicy::eOnWake );
    }

    auto ForwardRenderer::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        // The device and shader library must outlive any pending compilation.
        // Destroying the future joins its worker before releasing either graph.
        mPendingRenderState.reset();
        ClearMaterialRequirementCache();
        mState->mFrameGraph = nullptr;
        mState->mGeometryShading.SetSkyboxMaterial( material::MaterialHandle::CreateEmpty() );
        mState->mSkyboxMaterial.Reset();

        for ( auto &texture: mState->mSkyboxTextures ) {
            texture.Reset();
        }

        mState->mSkyboxStateInitialized = false;
        mState->mMousePickingModule.Invalidate();
        mLastRenderedScene = nullptr;
        mRequestedScene = nullptr;
        mWorldPrepared = false;
        mHasSceneOutput = false;
        mDevice = nullptr;
    }

    auto ForwardRenderer::PrepareWorld( const scene::World *world ) -> void {
        MKT_BEGIN_PROFILER();

        mWorldPrepared = false;
        const auto *scene{ world };

        if ( scene != mRequestedScene ) {
            mRequestedScene = scene;
            InvalidateSceneOutput();
        }

        UpdateRenderRequirements( scene );
        if ( !RebuildRenderState() ) {
            // Retain a completed image only for a rebuild within the same scene.
            return;
        }

        ApplyFrameSettings();

        if ( !BindSceneToPasses( scene ) ) {
            return;
        }

        mState->mFrameGraph->PrepareResources(
            [this]( FGResourcePreparationContext &context, core::Blackboard &blackboard ) {
                mState->mGeometryManagement.PrepareWorld( context, blackboard );
                if ( !mState->mPathMode ) {
                    mState->mWaterSimulation.PrepareWorld( context, blackboard );
                }
            } );

        mState->mRenderPrepass.PrepareWorld();
        mWorldPrepared = true;
    }

    auto ForwardRenderer::Render( core::f32 ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mWorldPrepared || !mState || !mState->mFrameGraph ) {
            return;
        }
        const auto *scene{ mRequestedScene };
        mState->SetCamera( mMainCamera );
        if ( mState->mVolumeModule.Prepare( scene, mMainCamera, mEnvironmentEnabled ? mAmbientScale : 0.0f, mState->mPathMode ) ) {
            mState->mPathTracing.GetRayTracingModule().ResetAccumulation();
            mState->mRayTracingPass.ResetAccumulation();
        }

        const auto environment{ mState->mSkyboxType == material::SkyboxType::eEquirectangular ? mState->mSkyboxTextures[0] : rhi::TextureHandle::CreateEmpty() };

        const core::f32 environmentScale{ mEnvironmentEnabled ? mAmbientScale : 0.0f };

        if ( mState->mPathMode ) {
            if ( !PreparePathTracingFrame( scene, environment, environmentScale ) ) {
                return;
            }
        }
        else {
            PrepareRasterFrame( scene, environment, environmentScale );
        }

        mState->mFrameGraph->Execute();
        if ( !mState->mPathMode ) {
            mState->mWaterSimulation.CommitSimulation();
        }
        mState->mFrameGraph->ExecuteReadbacks();

        mHasSceneOutput = true;
    }

    auto ForwardRenderer::ClearMaterialRequirementCache() -> void {
        // Release cache-owned material and scene-geometry references when the
        // renderer switches scenes or shuts down.
        mRequirementBindings.clear();
        mMaterialRequirements.clear();
        mRequirementCache.reset();
        mRequirementScene = nullptr;
        mRequirementChangesRevision = 0;
        mRequirementFrame = 0;
        mRequirementBindingCount = 0;
    }

    auto ForwardRenderer::GetSubsurfaceRequirement( const scene::World *scene ) -> bool {
        const auto cache{ scene ? scene->GetGeometryCache() : nullptr };
        if ( mRequirementScene != scene || mRequirementCache != cache ) {
            ClearMaterialRequirementCache();
            mRequirementScene = scene;
            mRequirementCache = cache;
        }
        if ( !scene ) {
            return false;
        }

        const auto &changes{ scene->GetGeometryChanges() };
        bool membershipChanged{};
        const auto pending{ changes->GetChangesSince( mRequirementChangesRevision, membershipChanged ) };
        for ( const auto &change: pending ) {
            membershipChanged |= change.mMembership;
        }
        mRequirementChangesRevision = changes->GetRevision();
        if ( membershipChanged ) {
            // A moved object/camera cannot change which materials require an
            // allocation. Binding edits notify this path; source edits use the
            // unique material revisions below, without another entity walk.
            const auto frame{ ++mRequirementFrame };
            const auto components{ scene->GetRegistry().view<scene::MaterialComponent>() };
            core::usize bindingCount{};

            for ( const auto [entity, component]: components.each() ) {
                ++bindingCount;
                const auto index{ entt::to_entity( entity ) };
                if ( index >= mRequirementBindings.size() ) {
                    mRequirementBindings.resize( core::usize{ index } + 1 );
                }
                auto &binding{ mRequirementBindings[index] };
                binding.mLastSeen = frame;
                const auto &source{ component.GetMaterialReference() };
                if ( binding.mEntity == entity && binding.mSource == source.GetPtr() ) {
                    continue;
                }

                // Full entity handles distinguish a recycled index. Owning one
                // handle per unique source also prevents pointer-identity reuse.
                if ( binding.mSource ) {
                    --mMaterialRequirements.at( binding.mSource ).mBindings;
                }
                binding.mEntity = entity;
                binding.mSource = source.GetPtr();
                if ( source ) {
                    auto [entry, inserted]{ mMaterialRequirements.try_emplace( source.GetPtr() ) };
                    if ( inserted ) {
                        entry->second.mSource = source;
                    }
                    ++entry->second.mBindings;
                }
            }

            // Removed components no longer appear in the binding walk above.
            // Retire their pins only on membership edits, including recycled IDs.
            for ( auto &binding: mRequirementBindings ) {
                if ( binding.mEntity != entt::null && binding.mLastSeen != frame ) {
                    if ( binding.mSource ) {
                        --mMaterialRequirements.at( binding.mSource ).mBindings;
                    }
                    binding = {};
                }
            }
            mRequirementBindingCount = bindingCount;
        }

        bool needsSubsurface{};
        for ( auto entry{ mMaterialRequirements.begin() }; entry != mMaterialRequirements.end(); ) {
            auto &requirement{ entry->second };
            if ( requirement.mBindings == 0 ) {
                entry = mMaterialRequirements.erase( entry );
                continue;
            }

            const auto *surface{ dynamic_cast<const material::SurfaceMaterial *>( requirement.mSource.GetPtr() ) };
            if ( surface && !surface->IsRevision( requirement.mRevision ) ) {
                requirement.mRevision = surface->GetRevision();
                requirement.mNeedsSubsurface = surface->GetShadingModel() == material::ShadingModel::eSubsurfaceScattering &&
                                              surface->GetAlphaMask() != material::AlphaMode::eBlend;
            }

            needsSubsurface |= requirement.mNeedsSubsurface;
            ++entry;
        }

        return needsSubsurface;
    }

    auto ForwardRenderer::UpdateRenderRequirements( const scene::World *scene ) -> void {
        MKT_BEGIN_PROFILER();

        const bool rayTracingPipelines{
            mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
            mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines )
        };

        const auto revision{ mState->mVideoModule.PrepareFrame( mMainCamera ? scene : nullptr ) };

        if ( revision != mVideoRevision ) {
            ResetPathAccumulation();
            mVideoRevision = revision;
        }

        // Shared materials determine graph allocation.
        const bool needsSubsurface{ GetSubsurfaceRequirement( mSettings.mRayTracing.mPathTracingEnabled ? nullptr : scene ) };

        if ( mSubsurfaceAllocated != needsSubsurface ) {
            mSubsurfaceAllocated = needsSubsurface;
            mRebuildPending = true;
        }

        const auto waterRefractionCapacity{ core::as<core::u32>( WaterRefractionModule::GetPlanes( scene ).size() ) };
        if ( waterRefractionCapacity != mWaterRefractionCapacity ) {
            mWaterRefractionCapacity = waterRefractionCapacity;
            mRebuildPending = true;
        }

        const bool needsFog{ scene && !mSettings.mRayTracing.mPathTracingEnabled &&
                             !scene->GetRegistry().view<scene::FogComponent>().empty() };
        const bool rasterCloudLighting{ !mSettings.mRayTracing.mPathTracingEnabled ||
            ( scene && !scene->GetRegistry().view<scene::LandscapeComponent>().empty() ) };
        const core::u32 cloudCapacity{ scene && rasterCloudLighting && mSettings.mClouds.mEnabled
            ? glm::min( core::as<core::u32>( scene->GetRegistry().view<scene::CloudComponent>().size() ), kMaxCloudVolumes ) : 0u };
        if ( cloudCapacity != mCloudVolumeCapacity ) {
            mCloudVolumeCapacity = cloudCapacity;
            mRebuildPending = true;
        }

        if ( mFogAllocated != needsFog ) {
            mFogAllocated = needsFog;
            mRebuildPending = true;
        }

        if ( scene && mMainCamera ) {
            // Off-screen geometry can still contribute to rays or be bent into
            // view. Keep it resident until those paths provide their own demands.
            const auto *sky{ scene->GetSkyLight() };
            const bool skyRays{ sky && sky->IsEnabled() && sky->IsOcclusionEnabled() && rayTracingPipelines };
            scene->UpdateStreamingView( this, *mMainCamera, mState->mPathMode || skyRays || waterRefractionCapacity != 0 );
        }

        // This is graph allocation only; each component selects its simulation.
        // Graph replacement retires the old GPU state safely when the scene no
        // longer contains GPU emitters, rather than mutating in-flight buffers.
        const bool needsGpuParticles{ scene && scene->HasGpuParticleSimulators() };
        if ( mGpuParticlesAllocated != needsGpuParticles ) {
            mGpuParticlesAllocated = needsGpuParticles;
            mRebuildPending = true;
        }
    }

    auto ForwardRenderer::RebuildRenderState() -> bool {
        MKT_BEGIN_PROFILER();

        if ( mPendingRenderState ) {
            if ( mPendingRenderState->mCompilation.wait_for( std::chrono::seconds{ 0 } ) != std::future_status::ready ) {
                return false;
            }

            auto pending{ eastl::move( mPendingRenderState ) };
            const bool meshletView{ mFinalImageType == FinalImageType::eMeshlets || mFinalImageType == FinalImageType::eMeshletsIndexed };
            const bool pendingMeshletView{ pending->mState->mFrameGraph->GetData<MeshletDebugViewData>().mColorImage.mHandle != 0 };
            const bool current{ meshletView == pendingMeshletView && SameRenderGraphSettings( pending->mSettings, mSettings ) &&
                                pending->mState->mTargetResolution == mTargetResolution &&
                                pending->mEnvironmentAllocated == mEnvironmentAllocated &&
                                pending->mSubsurfaceAllocated == mSubsurfaceAllocated && pending->mFogAllocated == mFogAllocated &&
                                pending->mCloudVolumeCapacity == mCloudVolumeCapacity &&
                                pending->mWaterRefractionCapacity == mWaterRefractionCapacity && pending->mGpuParticlesAllocated == mGpuParticlesAllocated };

            try {
                pending->mCompilation.get();
            } catch ( const std::exception &error ) {
                if ( current ) {
                    RestoreRenderStateSettings();
                }
                mRebuildPending = !current;
                MKT_CORE_LOGGER_ERROR( "Cannot rebuild scene render targets: {}. Keeping the previous targets.", error.what() );
                return current;
            }

            // Settings can change while compiling. Never publish stale resources
            // with a different resolution, denoiser method or scene allocation.
            if ( !current ) {
                mRebuildPending = true;
                return false;
            }

            auto previous{ mState };
            const bool previousHasOutput{ mHasSceneOutput };
            try {
                mState = eastl::move( pending->mState );
                mHasSceneOutput = false;
                CompleteRenderState();

                SetMainCamera( mMainCamera );
                SetClearColor( mClearColor );
                SetGamma( mGamma );
                SetExposure( mExposure );
                SetSkyboxBlur( mSkyboxBlur );
                SetAmbientScale( mAmbientScale );
                SetTonemapType( mToneMapping );
                SetRenderBackground( mBackground );
                SetSkyboxMaterial( previous->mSkyboxMaterial );
                SetEnvironmentLightingEnabled( mEnvironmentEnabled );
                SetEnableInfiniteGrid( mInfiniteGrid );
                SetEnablePolygonComplexity( mPolygonComplexity );

                // These edits do not invalidate a build; apply their latest values
                // rather than the values captured when registration started.
                mState->mShadowMapping.SetSoftShadowsEnabled( mSettings.mSoftShadowsEnabled );
                mState->mShadowMapping.SetShadowMappDistance( mSettings.mShadowDistance );
                SetOutlineStyle( mSettings.mSelectionOutlineColor, mSettings.mSelectionOutlineWidth );

                ( void )GetFinalImage( mFinalImageType );

                mState->mDebugOverlayModule.GetPhysicsSettings() = previous->mDebugOverlayModule.GetPhysicsSettings();
                mState->mDebugOverlayModule.GetSceneVolumeSettings() = previous->mDebugOverlayModule.GetSceneVolumeSettings();
            } catch ( const std::exception &error ) {
                mState = previous;
                mHasSceneOutput = previousHasOutput;

                RestoreRenderStateSettings();
                
                MKT_CORE_LOGGER_ERROR( "Cannot activate scene render targets: {}. Keeping the previous targets.", error.what() );
            }
            mRebuildPending = false;
            return true;
        }

        if ( !mRebuildPending ) {
            return true;
        }

        auto previous{ mState };
        try {
            // Registration stays on the render thread. Its callbacks retain the
            // new module instances; the worker captures no renderer or scene pointer.
            const auto dimensions{ GetRequestedTraceDimensions() };
            if ( !dimensions ) {
                return false;
            }
            mState = eastl::make_shared<WorldViewState>( mTargetResolution, *dimensions );
            RegisterRenderState();

            auto pending{ eastl::make_unique<PendingRenderState>() };
            pending->mState = mState;
            pending->mSettings = mSettings;
            pending->mEnvironmentAllocated = mEnvironmentAllocated;
            pending->mSubsurfaceAllocated = mSubsurfaceAllocated;
            pending->mFogAllocated = mFogAllocated;
            pending->mCloudVolumeCapacity = mCloudVolumeCapacity;
            pending->mWaterRefractionCapacity = mWaterRefractionCapacity;
            pending->mGpuParticlesAllocated = mGpuParticlesAllocated;
            mState = previous;

            pending->mCompilation = std::async( std::launch::async, [state = pending->mState] {
                state->mFrameGraph->Compile();
            } );
            mPendingRenderState = eastl::move( pending );
            mRebuildPending = false;
        } catch ( const std::exception &error ) {
            mState = previous;
            
            RestoreRenderStateSettings();

            mRebuildPending = false;
            MKT_CORE_LOGGER_ERROR( "Cannot prepare scene render targets: {}. Keeping the previous targets.", error.what() );
            return true;
        }

        return false;
    }

    auto ForwardRenderer::RestoreRenderStateSettings() -> void {
        MKT_BEGIN_PROFILER();

        mSubsurfaceAllocated = mState->mFrameGraph->GetBlackBoard().Contains<SubsurfaceScatteringInfo>();
        mFogAllocated = mState->mFrameGraph->GetBlackBoard().Contains<FogModuleInfo>();
        const auto *clouds{ mState->mFrameGraph->GetBlackBoard().TryGet<CloudsModuleInfo>() };
        mCloudVolumeCapacity = clouds ? core::as<core::u32>( clouds->mVolumes.size() ) : 0u;
        const auto *refraction{ mState->mFrameGraph->GetBlackBoard().TryGet<WaterRefractionInfo>() };
        mWaterRefractionCapacity = refraction ? core::as<core::u32>( refraction->mLayers.size() ) : 0u;
        mSettings.mClouds = mState->mCloudsModule.GetSettings();
        mSettings.mGtao = mState->mGtaoGraphSettings;
        mSettings.mSsaoEnabled = mState->mSsaoGraphEnabled;
        mSettings.mDenoiser = mState->mDenoiserSettings;
        mTargetResolution = mState->mTargetResolution;
        mSettings.mMultisampling = mState->mMultisampling;
        mSettings.mShadowQuality = mState->mShadowQuality;
        mSettings.mCascadedShadowsEnabled = mState->mCascadedShadowsEnabled;
        mSettings.mResolution = mTargetResolution;
        mSettings.mRayTracing.mPathTracingEnabled = mState->mPathMode;

        mGpuParticlesAllocated = mState->mParticleSimulation.IsGpuSimulationEnabled();
    }

    auto ForwardRenderer::BindSceneToPasses( const scene::World *scene ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( !mState->mFrameGraph ) {
            return false;
        }

        if ( scene != mLastRenderedScene ) {
            mState->mMousePickingModule.Invalidate();
            mLastRenderedScene = scene;
        }

        mState->mGuiModule.SetScene( scene );
        mState->mRenderPrepass.SetScene( scene );
        mState->mWeatherModule.SetScene( scene );
        mState->mWaterSimulation.SetScene( scene );
        mState->mPostEffectsPasses.SetScene( scene );
        mState->SetWorldState( scene ? scene->GetRenderState() : core::Ref<WorldRenderState>{} );
        mState->mGeometryManagement.SetScene( scene );
        mState->mDebugOverlayModule.SetScene( scene );
        mState->mDebugPasses.SetScene( scene );
        mState->mDebugPasses.SetInfoOverlayEnabled( mInfoOverlayEnabled && mOverlaysEnabled );
        mState->mTerrainGenerationModule.SetScene( scene );
        mState->mTextRendering.SetScene( scene );
        mState->mParticleSimulation.SetScene( scene );
        mState->mDisplayEffectsModule.SetScene( scene );
        mState->mGeometryShading.SetScene( scene );

        // Shadow maps serve raster-lit terrain and clipped water backgrounds.
        // Skip them in a traced world with neither of those receivers.
        const bool landscapes{ scene && !scene->GetRegistry().view<scene::LandscapeComponent>().empty() };
        mState->mShadowMapping.SetScene( mState->mPathMode && !landscapes && mWaterRefractionCapacity == 0 ? nullptr : scene );

        mState->mOutlineModule.SetEnabled( mOverlaysEnabled && scene != nullptr );

        return true;
    }

    auto ForwardRenderer::GetEnvironmentFaces() const -> eastl::array<rhi::TextureHandle, 6> {
        MKT_BEGIN_PROFILER();

        eastl::array<renderer::rhi::TextureHandle, 6> textures{};

        if ( mState->mSkyboxType == material::SkyboxType::eCubeFaces ) {
            constexpr material::SkyboxFace faces[]{ material::SkyboxFace::eRight, material::SkyboxFace::eLeft,
                material::SkyboxFace::eTop, material::SkyboxFace::eBottom, material::SkyboxFace::eBack, material::SkyboxFace::eFront };

            for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                textures[face] = mState->mSkyboxTextures[static_cast<core::usize>( faces[face] )];
            }
        }

        return textures;
    }

    auto ForwardRenderer::PreparePathTracingFrame( const scene::World *scene,
        const rhi::TextureHandle &environment, core::f32 environmentScale ) -> bool {
        if ( !mMainCamera ) {
            return false;
        }

        const bool atmosphereChanged{ mState->mAtmosModule.Prepare( scene, *mState->mFrameGraph ) };
        PrepareSurfaceEnvironmentFrame( scene, atmosphereChanged );

        const auto &atmosphere{ mState->mFrameGraph->GetOrCreate<AtmosphereModuleInfo>() };
        mState->mPathTracing.SetAtmosphere( mState->mAtmosModule.IsEnabled() ? &mState->mAtmosModule.GetData() : nullptr,
            { mState->mFrameGraph->GetTexture( atmosphere.mTransmittance ),
                mState->mFrameGraph->GetTexture( atmosphere.mMultipleScattering ),
                mState->mFrameGraph->GetTexture( atmosphere.mSkyView ) } );
        mState->mPathTracing.SetBackground( mBackground, mSkyboxBlur );
        mState->mPathTracing.SetEnvironmentFaces( GetEnvironmentFaces() );
        auto denoiser{ mSettings.mDenoiser };
        denoiser.mValidation = mFinalImageType == FinalImageType::eDenoiserValidation;
        // A distant cloud must not disable denoising for every visible solid.
        // Raygen rejects only primary segments that actually intersect a medium.
        // A sampled lens still has no single surface guide for the entire view.
        denoiser.mEnabled &= denoiser.mBackend != DenoiserBackend::eNrd ||
                             !( mMainCamera->GetDepthOfFieldSettings().mEnabled && !mMainCamera->IsOrthographic() );
        mState->mPathTracing.GetRayTracingModule().SetDenoiserSettings( denoiser );
        mState->mPathTracing.Prepare( scene, mMainCamera, mSettings.mRayTracing, environment, environmentScale, mExposure, mGamma );
        mState->mDenoiserModule.SetSettings( denoiser );
        mState->mDenoiserModule.Prepare( scene, mMainCamera, mState->mPathTracing.GetRayTracingModule() );

        return true;
    }

    auto ForwardRenderer::PrepareRasterFrame( const scene::World *scene,
        const rhi::TextureHandle &environment, core::f32 environmentScale ) -> void {
        MKT_BEGIN_PROFILER();

        const bool rayTracingPipelines{
            mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
            mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines )
        };

        mState->mShadowMapping.SetScene( scene );
        mState->mTextRendering.SetScene( scene );
        mState->mParticleSimulation.SetScene( scene );
        mState->mDisplayEffectsModule.SetScene( scene );

        mState->mIndirectIlluminationModule.SetSettings( mSettings.mScreenSpaceReflections );
        mState->mIndirectIlluminationModule.Prepare( scene, mMainCamera,
            rayTracingPipelines && mSettings.mRayTracing.mReflectionsEnabled );

        const bool atmosphereChanged{ mState->mAtmosModule.Prepare( scene, *mState->mFrameGraph ) };
        const bool atmosphereEnabled{ mState->mAtmosModule.IsEnabled() };

        if ( rayTracingPipelines ) {
            const auto &atmosphere{ mState->mFrameGraph->GetOrCreate<AtmosphereModuleInfo>() };
            mState->mRayTracingPass.SetAtmosphere( atmosphereEnabled ? &mState->mAtmosModule.GetData() : nullptr,
                { mState->mFrameGraph->GetTexture( atmosphere.mTransmittance ),
                    mState->mFrameGraph->GetTexture( atmosphere.mMultipleScattering ),
                    mState->mFrameGraph->GetTexture( atmosphere.mSkyView ) } );
            mState->mRayTracingPass.SetEnvironmentFaces( GetEnvironmentFaces() );
            auto raySettings{ mSettings.mRayTracing };
            if ( const auto *sky{ scene ? scene->GetSkyLight() : nullptr };
                raySettings.mAmbientOcclusionEnabled && sky && sky->IsEnabled() && sky->IsOcclusionEnabled() ) {
                // Honor the renderer's AO selection. Animated geometry resets
                // progressive RT history, so a sky light must not silently
                // introduce raw visibility samples into a raster scene.
                raySettings.mUseCosineWeightedAoSampling = true;
                raySettings.mAoMaxDistance = sky->GetOcclusionDistance();
                raySettings.mAoSamplesPerFrame = sky->GetOcclusionSamplesPerFrame();
            }
            auto denoiser{ mSettings.mDenoiser };
            denoiser.mValidation = mFinalImageType == FinalImageType::eDenoiserValidation;
            mState->mRayTracingPass.SetDenoiserSettings( denoiser );
            mState->mRayTracingPass.Prepare( scene, mMainCamera, raySettings, environment, environmentScale, mExposure, mGamma );
            mState->mDenoiserModule.SetSettings( denoiser );
            mState->mDenoiserModule.Prepare( scene, mMainCamera, mState->mRayTracingPass );
        }

        PrepareSurfaceEnvironmentFrame( scene, atmosphereChanged );
    }

    auto ForwardRenderer::PrepareSurfaceEnvironmentFrame( const scene::World *scene, bool atmosphereChanged ) -> void {
        const bool atmosphereEnabled{ mState->mAtmosModule.IsEnabled() };
        if ( mCloudVolumeCapacity ) {
            mState->mCloudsModule.SetSettings( mSettings.mClouds );
            mState->mCloudsModule.Prepare( scene, mMainCamera, atmosphereEnabled ? &mState->mAtmosModule.GetData() : nullptr,
                scene && scene->GetAtmosphereSettings().mAerialPerspective );
        }

        mState->mGeometryShading.SetAtmosphereEnabled( atmosphereEnabled );

        if ( atmosphereEnabled ) {
            mState->mGeometryShading.SetEnvironmentLightingEnabled( true );
            mState->mGeometryShading.SetAmbientScale( mAmbientScale );

            // The atmosphere owns IBL until the lighting source changes back.
            // Do not project an unrelated panorama over its generated cubemap.
            mState->mGeometryShading.SetSkyboxPassesEnabled( *mState->mFrameGraph, false );

            for ( cstr pass: { "PrefilterPass", "IrradiancePass" } ) {
                if ( atmosphereChanged ) {
                    mState->mFrameGraph->EnablePass( pass );
                }
                else {
                    mState->mFrameGraph->DisablePass( pass );
                }
            }
        }
        else if ( atmosphereChanged ) {
            // The two sources share filtered IBL targets. Restore the map
            // after leaving atmosphere mode, even if its asset did not change.
            mState->mSkyboxStateInitialized = false;
            SetSkyboxMaterial( mState->mSkyboxMaterial );
            mState->mGeometryShading.SetEnvironmentLightingEnabled( scene && scene->GetEnvironmentLightingSource() == EnvironmentLightingSource::eEnvironmentMap );
        }
    }

    auto ForwardRenderer::ApplyFrameSettings() -> void {
        MKT_BEGIN_PROFILER();

        mSettings.Sanitize();
        const bool aoDebug{ mFinalImageType == FinalImageType::eRayTracedAmbientOcclusion };
        mState->mRayTracingPass.SetAmbientOcclusionDebug( aoDebug );
        mState->mPathTracing.GetRayTracingModule().SetAmbientOcclusionDebug( aoDebug );

        const auto armatureMode{ mOverlaysEnabled ? mArmatureDebugMode : ArmatureDebugMode::eDisabled };
        const bool meshesVisible{ armatureMode != ArmatureDebugMode::eArmatureOnly };
        mState->mDebugPasses.SetArmatureMode( armatureMode );
        mState->mGeometryManagement.SetMeshesVisible( meshesVisible );
        mState->mPathTracing.GetRayTracingModule().SetMeshesVisible( meshesVisible );
        mState->mRayTracingPass.SetMeshesVisible( meshesVisible );

        // Restore each procedural draw's previous state when leaving armature-only mode.
        // Simulations, the background, grid, lights, and UI continue to run.
        constexpr eastl::array<cstr, 4> surfacePasses{
            "Terrain_RenderGeometry", "WaterSimulation_Render", "Grass_Render", "ParticleSimulation_Graphics"
        };

        for ( usize index{}; index < surfacePasses.size(); ++index ) {
            const auto name{ surfacePasses[index] };

            if ( !mState->mFrameGraph || !mState->mFrameGraph->IsPassPresent( name ) ) {
                continue;
            }

            if ( !meshesVisible ) {
                if ( !mState->mArmatureMeshesHidden ) {
                    mState->mArmatureHiddenPasses[index] = mState->mFrameGraph->GetNodeControl().mNodes.at( name ).mIsAlive;
                }

                mState->mFrameGraph->DisablePass( name );
            }
            else if ( mState->mArmatureMeshesHidden && mState->mArmatureHiddenPasses[index] ) {
                mState->mFrameGraph->EnablePass( name );
            }
        }

        mState->mArmatureMeshesHidden = !meshesVisible;

        // Display and ambient-occlusion effects.
        mState->mDisplayEffectsModule.SetChromaticAberration( mSettings.mChromaticAberration );
        mState->mDisplayEffectsModule.SetDepthOfFieldQuality( mSettings.mDepthOfFieldQuality, mSettings.mVisualizeDepthOfField );
        mState->mPostEffectsPasses.GetBloomSettings() = mSettings.mBloom;
        mState->mPostEffectsPasses.SetInfiniteGridSettings( mSettings.mInfiniteGrid );
        mState->mPostEffectsPasses.SetGtaoSettings( mSettings.mGtao );
        mState->mGeometryShading.SetEnableSsao( mSettings.mSsaoEnabled || mSettings.mGtao.mEnabled );
        mState->mGeometryShading.SetSsaoIntensity( mSettings.mGtao.mEnabled ? mSettings.mGtao.mIntensity : mSettings.mSsaoIntensity );

        const bool materialPreview{ mFinalImageType == FinalImageType::eGBuffer_Color ||
            mFinalImageType == FinalImageType::eGBuffer_Emissive || mFinalImageType == FinalImageType::eGBuffer_Normals ||
            mFinalImageType == FinalImageType::eGBuffer_Position };
        const bool landscapeReceiver{ mRequestedScene && !mRequestedScene->GetRegistry().view<scene::LandscapeComponent>().empty() };
        const bool postProcessNormals{ mState->mPostEffectsPasses.GetSceneNormalsRequired( mRequestedScene ) };
        mState->mRenderPrepass.SetGBufferGeometryEnabled( !mState->mPathMode || materialPreview || landscapeReceiver || postProcessNormals );

        // Geometry visibility and debug visualization.
        mState->mGeometryManagement.SetCullingDebugCamera( mSettings.mVisualizeFrustum ? mCullingDebugCamera : nullptr );
        mState->mGeometryManagement.SetFrustumCullingEnabled( mSettings.mFrustumCullingEnabled );
        mState->mCameraPass.SetVisualizeCascades( mSettings.mVisualizeCascades );
    }

    auto ForwardRenderer::GetFinalImage( FinalImageType type ) -> renderer::rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        const bool reconstruction{ type >= FinalImageType::eDlssNoisyColor && type <= FinalImageType::eDlssRoughness };
        if ( mSettings.mDenoiser.mReconstructionGuides != reconstruction ) {
            const auto previous{ mSettings };
            mSettings.mDenoiser.mReconstructionGuides = reconstruction;
            mRebuildPending |= !SameRenderGraphSettings( previous, mSettings );
        }
        // Meshlet resources are lazy. Entering/leaving rebuilds off-thread;
        // switching between the two comparisons only selects another pipeline.
        const bool previousMeshletView{ mFinalImageType == FinalImageType::eMeshlets || mFinalImageType == FinalImageType::eMeshletsIndexed };
        const bool meshletView{ type == FinalImageType::eMeshlets || type == FinalImageType::eMeshletsIndexed };
        mRebuildPending |= previousMeshletView != meshletView;
        mFinalImageType = type;
        mState->mDebugPasses.SetMeshletDebugViewEnabled( meshletView, type == FinalImageType::eMeshlets );
        mState->mDebugPasses.SetOverdrawDebugViewEnabled( type == FinalImageType::eOverdraw );
        mState->mDebugOverlayModule.SetPostProcessVolumeDebugEnabled( type == FinalImageType::ePostProcessVolumes );
        mState->mPresentationModule.SetFinalImageTarget( type );

        if ( mState->mFrameGraph && mState->mPathMode && !mState->mPathTracing.IsReady() ) {
            return renderer::rhi::TextureHandle::CreateEmpty();
        }

        if ( !mState->mFrameGraph ) {
            return renderer::rhi::TextureHandle::CreateEmpty();
        }

        // Both consumers share this pass; neither may disable the other's output.
        if ( type == FinalImageType::eWireframe || mPolygonComplexity ) {
            mState->mFrameGraph->EnablePass( "WireframePass" );
        }
        else {
            mState->mFrameGraph->DisablePass( "WireframePass" );
        }

        // This is a deferred operation, we can specify the final image output
        // but it is not until the next call to execute that we render it
        mState->mPresentationModule.SetFinalImageTarget( type );

        return mHasSceneOutput ? mState->mPresentationModule.GetFinalImage( *mState->mFrameGraph ) : rhi::TextureHandle{};
    }

    auto ForwardRenderer::SetMainCamera( const scene::SceneCamera *camera ) -> void {
        MKT_BEGIN_PROFILER();
        mMainCamera = camera;

        // Keep world rendering, picking and canvas projection on the same camera snapshot.
        mState->mAtmosModule.SetCamera( camera );
        mState->mGuiModule.SetCamera( camera );
        mState->mCameraPass.SetCamera( camera );
        mState->mWeatherModule.SetCamera( camera );
        mState->mRenderPrepass.SetCamera( camera );
        mState->mTextRendering.SetCamera( camera );
        mState->mParticleSimulation.SetCamera( camera );
        mState->mShadowMapping.SetCamera( camera );
        mState->mDebugOverlayModule.SetCamera( camera );
        mState->mPostEffectsPasses.SetCamera( camera );
        mState->mGeometryManagement.SetCamera( camera );
        mState->mDisplayEffectsModule.SetCamera( camera );
        mState->mWaterSimulation.SetCamera( camera );
        mState->mTerrainGenerationModule.SetCamera( camera );
        mState->mIndirectIlluminationModule.SetCamera( camera );
    }

    auto ForwardRenderer::SetClearColor( const renderer::rhi::Color &color ) -> void {
        MKT_BEGIN_PROFILER();
        mClearColor = color;
        mState->mGeometryShading.SetClearColor( color );
    }

    auto ForwardRenderer::SetTonemapType( ToneMapper type ) -> void {
        MKT_BEGIN_PROFILER();
        mToneMapping = type;
        mState->mTonemapModule.SetToneMapping( type );
    }

    auto ForwardRenderer::SetGamma( core::f32 gamma ) -> void {
        MKT_BEGIN_PROFILER();
        mGamma = gamma;
        mState->mGeometryShading.SetGamma( gamma );
        mState->mCameraPass.SetGamma( gamma );
        mState->mPostEffectsPasses.SetGamma( gamma );
        mState->mTonemapModule.SetGamma( gamma );
    }

    auto ForwardRenderer::SetExposure( core::f32 exposure ) -> void {
        MKT_BEGIN_PROFILER();
        mExposure = exposure;

        mState->mGeometryShading.SetExposure( exposure );
        mState->mCameraPass.SetExposure( exposure );
        mState->mPostEffectsPasses.SetExposure( exposure );
        mState->mTonemapModule.SetExposure( exposure );
    }

    auto ForwardRenderer::SetEnableSsao( bool enabled ) -> void {
        MKT_BEGIN_PROFILER();
        const auto previous{ mSettings };
        mSettings.mSsaoEnabled = enabled;
        if ( enabled ) {
            mSettings.mGtao.mEnabled = false;
        }
        mRebuildPending |= !SameRenderGraphSettings( previous, mSettings );

        // Bypass screen-space occlusion in PBR while retaining the AO textures
        // for inspection. Material occlusion maps still contribute normally.
        mState->mGeometryShading.SetEnableSsao( enabled || mSettings.mGtao.mEnabled );
    }

    auto ForwardRenderer::IsSsaoEnabled() const -> bool {
        return mSettings.mSsaoEnabled;
    }

    auto ForwardRenderer::SetSsaoIntensity( core::f32 intensity ) -> void {
        MKT_BEGIN_PROFILER();

        mSettings.mSsaoIntensity = intensity;
        mState->mGeometryShading.SetSsaoIntensity( intensity );
    }

    auto ForwardRenderer::GetSsaoIntensity() const -> core::f32 {
        return mSettings.mSsaoIntensity;
    }

    auto ForwardRenderer::GetBloomSettings() -> BloomSettings & {
        MKT_BEGIN_PROFILER();
        return mSettings.mBloom;
    }

    auto ForwardRenderer::GetShadowDiagnostics() const -> const ShadowDiagnostics & {
        MKT_BEGIN_PROFILER();
        return mState->mShadowMapping.GetDiagnostics();
    }

    auto ForwardRenderer::SetSkyboxBlur( core::f32 blur ) -> void {
        MKT_BEGIN_PROFILER();
        mSkyboxBlur = blur;
        mState->mGeometryShading.SetSkyboxBlur( blur );
    }

    auto ForwardRenderer::SetAmbientScale( core::f32 ambient ) -> void {
        MKT_BEGIN_PROFILER();
        mAmbientScale = ambient;
        mState->mGeometryShading.SetAmbientScale( ambient );
    }

    auto ForwardRenderer::SetShadowMappDistance( core::f32 distance ) -> void {
        MKT_BEGIN_PROFILER();
        mSettings.mShadowDistance = distance;
        mSettings.Sanitize();
        mState->mShadowMapping.SetShadowMappDistance( mSettings.mShadowDistance );
    }

    auto ForwardRenderer::SetEnablePolygonComplexity( bool value ) -> void {
        MKT_BEGIN_PROFILER();
        mPolygonComplexity = value;

        if ( !mState->mFrameGraph || !mState->mFrameGraph->IsPassPresent( "WireframePass" ) ) {
            return;
        }

        if ( value || mFinalImageType == FinalImageType::eWireframe ) {
            mState->mFrameGraph->EnablePass( "WireframePass" );
        }
        else {
            mState->mFrameGraph->DisablePass( "WireframePass" );
        }

        mState->mGeometryShading.SetMergeWireframeToFinalOutput( value );
    }

    auto ForwardRenderer::SetSkyboxMaterial( material::MaterialHandle material ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mState->mFrameGraph ) {
            return;
        }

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

        // Scene updates synchronize every frame. Rebuild the expensive maps
        // only when their inputs change, including edits to the same material.
        // Ambient strength and camera clear flags do not change these textures.
        if ( mState->mSkyboxStateInitialized && material == mState->mSkyboxMaterial &&
             type == mState->mSkyboxType && textures == mState->mSkyboxTextures &&
             ( !material || material->GetGraph()->GetRevision() == mState->mSkyboxGraphRevision ) ) {
            return;
        }

        mState->mSkyboxStateInitialized = true;
        mState->mSkyboxMaterial = material;

        // Rebuild only when crossing between absent and present environments.
        // Old targets remain owned by any outstanding command recordings.
        if ( mEnvironmentAllocated != static_cast<bool>( material ) ) {
            mEnvironmentAllocated = static_cast<bool>( material );
            mRebuildPending = true;
        }

        mState->mSkyboxGraphRevision = material ? material->GetGraph()->GetRevision() : 0;
        mState->mSkyboxType = type;
        mState->mSkyboxTextures = textures;

        if ( material.IsEmpty() ) {
            mState->mGeometryShading.SetSkyboxMaterial( material::MaterialHandle::CreateEmpty() );

            if ( mState->mFrameGraph ) {
                // Derived maps belong to the previous environment. Keep them
                // dormant until a valid replacement schedules regeneration.
                mState->mGeometryShading.SetSkyboxPassesEnabled( *mState->mFrameGraph, false );

                for ( core::cstr pass: { "PrefilterPass", "IrradiancePass" } ) {
                    mState->mFrameGraph->DisablePass( pass );
                }
            }

            return;
        }

        mState->mGeometryShading.SetSkyboxMaterial( material );

        // These passes sleep after every run,
        // we need to re-enable it again so it runs once again
        // on the next call to execute
        mState->mFrameGraph->EnablePass( "PrefilterPass" );
        mState->mFrameGraph->EnablePass( "IrradiancePass" );
        mState->mGeometryShading.SetSkyboxPassesEnabled( *mState->mFrameGraph, true );
    }

    auto ForwardRenderer::SetEnvironmentLightingEnabled( bool enabled ) -> void {
        MKT_BEGIN_PROFILER();
        mEnvironmentEnabled = enabled;
        mState->mGeometryShading.SetEnvironmentLightingEnabled( enabled );
    }

    auto ForwardRenderer::SetRenderBackground( SceneBackgroundType bg ) -> void {
        MKT_BEGIN_PROFILER();
        mBackground = bg;

        mState->mAtmosModule.SetSkyVisible( bg != SceneBackgroundType::eClearColor );
        mState->mGeometryShading.SetRenderBackground( bg );
    }

    auto ForwardRenderer::GetSettings() const -> SceneRenderSettings {
        return mSettings;
    }

    auto ForwardRenderer::IsPreparing() const -> bool {
        return mPendingRenderState != nullptr || mRebuildPending;
    }

    auto ForwardRenderer::IsDenoiserActive() const -> bool {
        return mState->mDenoiserModule.IsActive();
    }

    auto ForwardRenderer::GetPathSampleCount() const -> core::u32 {
        return mState->mPathTracing.GetSampleCount();
    }

    auto ForwardRenderer::ResetPathAccumulation() -> void {
        mState->mPathTracing.ResetAccumulation();
        mState->mPathTracing.GetRayTracingModule().ResetReconstructionHistory();
        ++mSettings.mDenoiser.mResetRevision;
    }

    auto ForwardRenderer::InvalidateSceneOutput() -> void {
        mHasSceneOutput = false;
        CancelPick();
        ResetPathAccumulation();
        mState->mRayTracingPass.ResetAccumulation();
        mState->mPathTracing.GetRayTracingModule().ResetReconstructionHistory();
        mState->mRayTracingPass.ResetReconstructionHistory();
        // A scene replacement invalidates temporal guides as well as colour.
        // This is separate from video-frame accumulation resets, which retain
        // NRD's responsive history within the same scene.
        ++mSettings.mDenoiser.mResetRevision;
    }

    auto ForwardRenderer::GetRayTracingError() const -> const eastl::string & {
        if ( const auto &error{ mState->mDenoiserModule.GetError() }; !error.empty() ) {
            return error;
        }
        return mState->mPathMode ? mState->mPathTracing.GetError() : mState->mRayTracingPass.GetError();
    }

    auto ForwardRenderer::ApplySettings( SceneRenderSettings settings ) -> void {
        const bool rayTracingPipelines{
            mDevice->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
            mDevice->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines )
        };

        settings.Sanitize();

        settings.mRayTracing.mPathTracingEnabled &= rayTracingPipelines;
        settings.mRayTracing.mShadowsEnabled &= rayTracingPipelines;
        settings.mRayTracing.mReflectionsEnabled &= rayTracingPipelines;
        settings.mRayTracing.mGlobalIlluminationEnabled &= rayTracingPipelines;
        settings.mRayTracing.mAmbientOcclusionEnabled &= rayTracingPipelines;

        mRebuildPending |= !SameRenderGraphSettings( settings, mSettings );

        SetRenderResolution( settings.mResolution );
        SetMultisampling( settings.mMultisampling );

        settings.mMultisampling = mSettings.mMultisampling;
        mSettings = settings;
        mState->mShadowMapping.SetSoftShadowsEnabled( mSettings.mSoftShadowsEnabled );
        // Distance only changes cascade fitting; the graph and textures remain valid.
        mState->mShadowMapping.SetShadowMappDistance( mSettings.mShadowDistance );
        SetOutlineStyle( mSettings.mSelectionOutlineColor, mSettings.mSelectionOutlineWidth );
    }

    auto ForwardRenderer::SetMultisampling( rhi::Multisampling multisampling ) -> void {
        MKT_BEGIN_PROFILER();

        if ( core::as<core::u32>( multisampling ) > core::as<core::u32>( rhi::Multisampling::eMsaaX16 ) ) {
            multisampling = rhi::Multisampling::eMsaaX1;
        }

        const auto maximum{ mDevice->GetMaxSceneMultisampling() };

        if ( core::as<core::u32>( multisampling ) > core::as<core::u32>( maximum ) ) {
            multisampling = maximum;
        }
        // Support can have gaps: choose the highest supported level no greater
        // than requested. Construction and ApplySettings both use this setter.
        while ( multisampling != renderer::rhi::Multisampling::eMsaaX1 && !mDevice->SupportsSceneMultisampling( multisampling ) ) {
            multisampling = core::as<renderer::rhi::Multisampling>( core::as<core::u32>( multisampling ) - 1 );
        }

        mRebuildPending |= mSettings.mMultisampling != multisampling;
        mSettings.mMultisampling = multisampling;
    }

    auto ForwardRenderer::SetRenderResolution( rhi::RenderResolution resolution ) -> void {
        MKT_BEGIN_PROFILER();

        if ( core::as<unsigned>( resolution ) > static_cast<unsigned>( renderer::rhi::RenderResolution::e3120P ) ) {
            resolution = renderer::rhi::RenderResolution::e1080P;
        }

        mRebuildPending |= mTargetResolution != resolution;
        mTargetResolution = resolution;
        mSettings.mResolution = resolution;
    }

    auto ForwardRenderer::GetRequestedTraceDimensions() -> eastl::optional<core::uint2> {
        const auto viewport{ GetRenderDimensions( mTargetResolution ) };
        const auto &denoiser{ mSettings.mDenoiser };
        if ( !mSettings.mRayTracing.mPathTracingEnabled || !denoiser.mEnabled ||
             denoiser.mBackend != DenoiserBackend::eDlss || denoiser.mDlssInputResolution == DlssInputResolution::eNative ) {
            return viewport;
        }
        const auto sizes{ mDevice->GetDenoiserInputSizes( DenoiserDescription{
            .mType = ImageDenoiserType::eDlssRayReconstruction,
            .mOutputSize = viewport,
        } ) };
        if ( sizes.mSupport == DenoiserSupport::ePreparing ) {
            return eastl::nullopt;
        }
        if ( sizes.mSupport != DenoiserSupport::eAvailable ) {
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

    auto ForwardRenderer::GetTraceDimensions() const -> core::uint2 {
        return mState->mTraceDimensions;
    }

    auto ForwardRenderer::GetFinalImageType() const -> FinalImageType {
        return mFinalImageType;
    }

    auto ForwardRenderer::GetRenderResolution() const -> rhi::RenderResolution {
        MKT_BEGIN_PROFILER();
        return mState->mTargetResolution;
    }

    auto ForwardRenderer::SetEnableInfiniteGrid( bool value ) -> void {
        MKT_BEGIN_PROFILER();
        mInfiniteGrid = value;

        if ( !mState->mFrameGraph || !mState->mFrameGraph->IsPassPresent( "InfiniteGrid" ) ) {
            return;
        }

        if ( value ) {
            mState->mFrameGraph->EnablePass( "InfiniteGrid" );
        }
        else {
            mState->mFrameGraph->DisablePass( "InfiniteGrid" );
        }
    }

    auto ForwardRenderer::GetInstanceUploadStatistics() const -> const SceneUploadStatistics & {
        return mState->mGeometryManagement.GetInstanceUploadStatistics();
    }

    auto ForwardRenderer::GetMaterialUploadStatistics() const -> const SceneUploadStatistics & {
        return mState->mGeometryManagement.GetMaterialUploadStatistics();
    }

    auto ForwardRenderer::GetSharedMaterialCount() const -> core::usize {
        return mState->mGeometryManagement.GetSharedMaterialCount();
    }

    auto ForwardRenderer::GetSceneVolumeSettings() -> SceneVolumeSettings & {
        MKT_BEGIN_PROFILER();
        return mState->mDebugOverlayModule.GetSceneVolumeSettings();
    }

    auto ForwardRenderer::SetArmatureDebugMode( ArmatureDebugMode mode ) -> void {
        mArmatureDebugMode = mode <= ArmatureDebugMode::eArmatureOnly ? mode : ArmatureDebugMode::eDisabled;
    }

    auto ForwardRenderer::GetPhysicsDebugSettings() -> physics::PhysicsDebugDrawSettings & {
        MKT_BEGIN_PROFILER();
        return mState->mDebugOverlayModule.GetPhysicsSettings();
    }

    auto ForwardRenderer::GetPhysicsDebugLineCount() const -> core::u32 {
        MKT_BEGIN_PROFILER();
        return mState->mDebugOverlayModule.GetPhysicsLineCount();
    }

    auto ForwardRenderer::GetDroppedPhysicsDebugLineCount() const -> core::usize {
        MKT_BEGIN_PROFILER();
        return mState->mDebugOverlayModule.GetDroppedPhysicsLineCount();
    }

    auto ForwardRenderer::DisablePass( eastl::string_view passName ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mState->mFrameGraph ) {
            return;
        }

        mState->mFrameGraph->DisablePass( passName );
    }

    auto ForwardRenderer::EnablePass( eastl::string_view passName ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mState->mFrameGraph ) {
            return;
        }

        mState->mFrameGraph->EnablePass( passName );
    }

    auto ForwardRenderer::ReadPixel( core::u32 x, core::u32 y ) const -> core::u32 {
        MKT_BEGIN_PROFILER();
        return mState->mMousePickingModule.ReadPixel( x, y );
    }

    auto ForwardRenderer::RequestPick( const ReadPixelViewportInfo &viewport ) -> bool {
        MKT_BEGIN_PROFILER();
        return mHasSceneOutput && mState->mFrameGraph && mState->mFrameGraph->IsPassPresent( "ObjectSelection_Render" ) &&
               mLastRenderedScene && mState->mMousePickingModule.RequestPixel( viewport );
    }

    auto ForwardRenderer::CancelPick() -> void {
        MKT_BEGIN_PROFILER();
        mState->mMousePickingModule.CancelPendingPick();
    }

    auto ForwardRenderer::SetOutlineStyle( const core::float4 &color, core::f32 width ) -> void {
        MKT_BEGIN_PROFILER();
        // Keep style on the module so graph replacement cannot lose it during setup.
        mState->mOutlineModule.SetStyle( color, width );
    }

    auto ForwardRenderer::SetTextureDropHover( core::u32 id ) -> void {
        mState->mOutlineModule.SetTextureDropHover( id );
    }

    auto ForwardRenderer::ReadSelectionRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32> {
        return mState->mMousePickingModule.ReadRectangle( first, last );
    }

    auto ForwardRenderer::GetPickResult() -> eastl::optional<core::u32> {
        MKT_BEGIN_PROFILER();
        return mState->mMousePickingModule.GetPickResult();
    }

    auto ForwardRenderer::ReadPixel( const ReadPixelViewportInfo &ínfo ) const -> core::u32 {
        MKT_BEGIN_PROFILER();
        return mState->mMousePickingModule.ReadPixel( ínfo );
    }

    auto ForwardRenderer::GetNodeControl() const -> const FGNodeControl & {
        MKT_BEGIN_PROFILER();

        if ( !mState->mFrameGraph ) {
            static const FGNodeControl empty{};
            return empty;
        }

        return mState->mFrameGraph->GetNodeControl();
    }

    auto ForwardRenderer::SetOutputForPreview( bool ) -> void {
        // Forward previews use the same presentation output as ordinary views.
    }

    auto ForwardRenderer::IsRenderAvailable() const -> bool {
        return HasFrameGraph();
    }

    auto ForwardRenderer::HasFrameGraph() const -> bool {
        MKT_BEGIN_PROFILER();
        return mState->mFrameGraph != nullptr;
    }

    auto ForwardRenderer::GetPassList() const -> const ankerl::unordered_dense::map<eastl::string, FrameGraphPass> & {
        MKT_BEGIN_PROFILER();
        return GetNodeControl().mNodes;
    }

    auto ForwardRenderer::GetPassStatistics() const -> const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> & {
        MKT_BEGIN_PROFILER();

        if ( !mState->mFrameGraph ) {
            static const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> empty{};
            return empty;
        }

        return mState->mFrameGraph->GetStatisticsManager().GetStatistics();
    }

    auto ForwardRenderer::GetGpuProfiler() const -> GpuQueryProfiler * {
        return mState->mFrameGraph ? MKT_ADDRESSOF( mState->mFrameGraph->GetGpuProfiler() ) : nullptr;
    }

    auto ForwardRenderer::SetCullingDebugCamera( const scene::Camera *camera ) -> void {
        mCullingDebugCamera = camera;
    }

    auto ForwardRenderer::SetInfoOverlayEnabled( bool enabled ) -> void {
        mInfoOverlayEnabled = enabled;

        if ( mState ) {
            mState->mDebugPasses.SetInfoOverlayEnabled( enabled && mOverlaysEnabled );
        }
    }

    auto ForwardRenderer::GetStatistics() const -> FrameGraphStatistics {
        return mState && mState->mFrameGraph ? mState->mFrameGraph->GetStatistics() : FrameGraphStatistics{};
    }

    auto ForwardRenderer::SetEditorOverlaysEnabled( bool enabled ) -> void {
        mOverlaysEnabled = enabled;
    }

    auto ForwardRenderer::GetFinalImage() -> rhi::TextureHandle {
        return GetFinalImage( mFinalImageType );
    }

}// namespace mikoto::renderer
