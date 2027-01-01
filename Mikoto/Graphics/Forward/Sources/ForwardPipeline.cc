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


#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Forward/ForwardRenderer.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/PostProcessing/PostProcessModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>
#include <Graphics/Modules/Surfaces/UserShaderWorld.hh>

#include <Material/SkyboxMaterial.hh>

#include <Scene/World.hh>

namespace mikoto::graphics {

    // Registers the frame-graph smoke-test passes: hello triangle, texture readback to an
    // image in the user's cache, compute readback. Nothing consumes them; the texture readback
    // copy alone cost about 0.16 ms every frame.
    static constexpr bool kRegisterGraphTestPasses{ false };

    // Compute work that overlaps well with raster. Only the queue tag is set here; the
    // scheduler decides per frame ( SceneRenderSettings::mAsyncComputeEnabled ).
    static constexpr eastl::string_view kAsyncComputePassPrefixes[]{
        "GTAO_",
        "Ssao_",
        "Cortao_",
        "ShadowMaps_",
        "WaterSimulation_Coast_",
        "WaterSimulation_Wake",
        "Pass_Clouds_",
        "Fog_",
    };

    struct PipelineContext {
        WorldViewState &mState;
        FrameGraph &mGraph;
        const RenderGraphKey &mKey;
        const SceneRenderSettings &mSettings;
        rhi::IGpuDevice *mDevice{};

        MKT_NODISCARD auto IsDeferred() const -> bool {
            return mKey.mShadingPath == ShadingPath::eDeferred;
        }

        // Raster passes draw with the graph's sample count; path tracing composites single-sampled.
        MKT_NODISCARD auto GetMultisampling() const -> rhi::Multisampling {
            return mKey.mPathTracing ? rhi::Multisampling::eMsaaX1 : mKey.mMultisampling;
        }
    };

    using PipelineStep = auto ( * )( PipelineContext & ) -> void;

    // Steps. Each registers a group of passes that always appear together, in this order.

    // Things a client asks the renderer for, and the graph has no word for.
    static auto IsAskedFor( const PipelineContext &context, const SceneRendererFlags flag ) -> bool {
        return context.mKey.mFlags.Has( flag );
    }

    static auto RegisterVideoDecode( PipelineContext &context ) -> void {
        context.mState.mMediaPlayer.RegisterPasses( context.mGraph );
    }

    static auto RegisterVolumeUpload( PipelineContext &context ) -> void {
        context.mState.mVolumeModule.RegisterUpload( context.mGraph );
    }

    // Static procedural textures: generated and exported once per graph.
    static auto RegisterProceduralNoise( PipelineContext &context ) -> void {
        context.mState.mRenderPrepass.RegisterPerlinNoise( context.mGraph );
        context.mState.mRenderPrepass.RegisterFractalBrownianMotion( context.mGraph );
    }

    // Cloud sunlight queries the generated terrain independently of the shadow cascades.
    static auto RegisterTerrainGeneration( PipelineContext &context ) -> void {
        context.mState.mTerrainModule.RegisterTerrainGeneration( context.mGraph );
    }

    // Cloud light grids precede surface lighting; view reconstruction comes after the last
    // opaque and fog resolve so MSAA cannot erase it. In path tracing the model products are made
    // for the path tracer, which traces their density as a medium, and the lighting products only
    // for grass ( RenderGraphKey::mCloudLighting ); nothing is composited.
    static auto RegisterCloudModel( PipelineContext &context ) -> void {
        if ( !context.mKey.mCloudVolumes ) {
            return;
        }

        auto &clouds{ context.mState.mCloudsModule };
        clouds.SetSettings( context.mSettings.mClouds );
        clouds.RegisterResources( context.mGraph, context.mKey.mCloudVolumes );
        clouds.RegisterModelPasses( context.mGraph );
    }

    static auto RegisterGraphTests( PipelineContext &context ) -> void {
        if constexpr ( kRegisterGraphTestPasses ) {
            context.mState.mDebugPasses.RegisterTrianglePass( context.mGraph );
            context.mState.mDebugPasses.RegisterTexturePass( context.mGraph );
            context.mState.mDebugPasses.RegisterSimpleComputePass( context.mGraph );
        }
    }

    // The decals' records and BVH. Only resources and the upload: it precedes the camera, which hands
    // the decal frame to every surface pass. Binning into clusters follows the light culling.
    static auto RegisterDecalResources( PipelineContext &context ) -> void {
        context.mState.mDecalModule.RegisterResources( context.mGraph );
    }

    // Raster shading only: the path tracer traces reflections.
    static auto RegisterReflectionProbeResources( PipelineContext &context ) -> void {
        context.mState.mReflectionProbeModule.RegisterResources( context.mGraph );
    }

    // Raster shading only: with the sky alone there is nothing to look up.
    static auto RegisterAmbientLight( PipelineContext &context ) -> void {
        if ( context.mKey.mIndirectLighting != IndirectLighting::eEnvironment ) {
            context.mState.mAmbientLight.RegisterResources( context.mGraph, context.mKey.mIndirectLighting == IndirectLighting::eRayTraced );
        }
    }

    // Material decals into the DBuffer, once every pass that writes the prepass depth has run.
    static auto RegisterDecalBuffer( PipelineContext &context ) -> void {
        context.mState.mDecalModule.RegisterDecalBuffer( context.mGraph, context.mKey.mResolution );
    }

    // Raster only: the path tracer traces through the volumes themselves.
    static auto RegisterAir( PipelineContext &context ) -> void {
        context.mState.mAir.RegisterResources( context.mGraph, context.mKey.mFog, context.mKey.mSmoke );
    }

    // Only resources and the upload: it precedes the camera, which hands the weather to every surface pass.
    static auto RegisterWeatherResources( PipelineContext &context ) -> void {
        if ( context.mKey.mWeather ) {
            context.mState.mWeather.RegisterResources( context.mGraph );
        }
    }

    // What keeps rain away, and tracks in snow: before the first surface gets wet.
    static auto RegisterWeatherMaps( PipelineContext &context ) -> void {
        if ( context.mKey.mWeather ) {
            context.mState.mWeather.RegisterMaps( context.mGraph );
        }
    }

    // Over glass, water and fog; each drop asks what air lies in front of it.
    static auto RegisterPrecipitation( PipelineContext &context ) -> void {
        if ( context.mKey.mWeather ) {
            context.mState.mWeather.RegisterPrecipitation( context.mGraph );
        }
    }

    static auto RegisterLensDrops( PipelineContext &context ) -> void {
        if ( context.mKey.mWeather ) {
            context.mState.mWeather.RegisterLens( context.mGraph );
        }
    }

    static auto RegisterCamera( PipelineContext &context ) -> void {
        context.mState.mCameraPass.RegisterCameraSetupPass( context.mGraph );
    }

    static auto RegisterSceneGeometry( PipelineContext &context ) -> void {
        context.mState.mGeometryManagement.RegisterScene( context.mGraph );
        context.mState.mGeometryManagement.RegisterCameraCulling( context.mGraph, context.mKey.mResolution );
    }

    static auto RegisterDepthPrepass( PipelineContext &context ) -> void {
        context.mState.mRenderPrepass.RegisterAabb( context.mGraph );
        context.mState.mRenderPrepass.RegisterLightCulling( context.mGraph );
        context.mState.mDecalModule.RegisterCulling( context.mGraph );

        if ( context.mGraph.Exists<ReflectionProbeModuleInfo>() ) {
            context.mState.mReflectionProbeModule.RegisterCulling( context.mGraph );
        }

        context.mState.mRenderPrepass.RegisterDepthPrepass( context.mGraph );
        context.mState.mGeometryManagement.RegisterClusterCulling( context.mGraph, VirtualPhase::eFirst );
        context.mState.mRenderPrepass.RegisterClusterDepth( context.mGraph, VirtualPhase::eFirst );
    }

    // Two-phase occlusion: Hi-Z of the seed depth, the final cull, then the missed instances.
    static auto RegisterOcclusionCulling( PipelineContext &context ) -> void {
        context.mState.mGeometryManagement.RegisterOcclusionCulling( context.mGraph );
        context.mState.mRenderPrepass.RegisterOcclusionRecovery( context.mGraph );
        context.mState.mGeometryManagement.RegisterClusterCulling( context.mGraph, VirtualPhase::eSecond );
        context.mState.mRenderPrepass.RegisterClusterDepth( context.mGraph, VirtualPhase::eSecond );
    }

    static auto RegisterGBuffer( PipelineContext &context ) -> void {
        context.mState.mRenderPrepass.RegisterGBuffer( context.mGraph );
    }

    // Each pixel's material, once the visibility buffer and the decals are complete.
    static auto RegisterSurfaces( PipelineContext &context ) -> void {
        context.mState.mSurfaces.RegisterPasses( context.mGraph, context.IsDeferred() );

        if ( context.IsDeferred() ) {
            context.mState.mTerrainModule.RegisterSurface( context.mGraph );
            context.mState.mImpostorModule.RegisterSurface( context.mGraph );
            context.mState.mSurfaces.RegisterStatistics( context.mGraph );
        }
    }

    // From the finished visibility buffer: which textures the picture needs, and how large.
    static auto RegisterTextureRequests( PipelineContext &context ) -> void {
        const auto size{ rhi::GetRenderDimensions( context.mKey.mResolution ) };
        context.mState.mTextureRequests.RegisterPasses( context.mGraph, { size.x, size.y } );
    }

    // Terrain and blade depth precede shadows and lighting, and give Hi-Z the real terrain
    // surface; colour comes later in the HDR pass.
    static auto RegisterTerrainSurface( PipelineContext &context ) -> void {
        context.mState.mTerrainModule.RegisterTerrainLod( context.mGraph );
        context.mState.mTerrainModule.RegisterTerrainDepth( context.mGraph, context.mKey.mTerrainVirtualTexture, context.IsDeferred() );
        context.mState.mGrassModule.RegisterGrassPreparation( context.mGraph );
    }

    // The world's strand hair, for the raster strands, the traced hair surfaces and hair
    // shadows on other surfaces. Only imports: it precedes the camera, which hands the
    // grooms to every surface pass.
    static auto RegisterHairPreparation( PipelineContext &context ) -> void {
        context.mState.mHairModule.RegisterHairPreparation( context.mGraph );
    }

    // Order-independent transparency's targets, grid and frame record ( TransparencyModule ). Only
    // resources and the record's upload: it precedes the camera, which hands the record to every
    // surface pass.
    static auto RegisterTransparencyResources( PipelineContext &context ) -> void {
        context.mState.mTransparencyModule.RegisterResources( context.mGraph );
    }

    // Before any transparent client shades: the accumulation targets are cleared, and with the
    // order-independent grid every client marks its depth slices ( occupancy ), the slices are
    // packed onto the budget ( warp ), every client adds its extinction ( splat ) and the grid is
    // integrated toward the camera. Meshes need the scene's depth, hair its simulated strands and
    // particles their sorted lists, so this follows opaque shading and particle simulation.
    // Passes of the features other modules add to every view ( IViewFeature ).
    static auto RegisterViewFeatures( PipelineContext &context, ViewFeatureStage stage, core::u32 transparencyStage = 0 ) -> void {
        for ( const auto &feature: context.mState.mFeatures ) {
            feature->RegisterPasses( context.mGraph, stage, transparencyStage );
        }
    }

    // The parameters of a project's own shaders, for everything they do in the view.
    static auto RegisterUserShaders( PipelineContext &context ) -> void {
        context.mState.mUserShaders.RegisterUpload( context.mGraph, context.mKey.mUserShaders );
    }

    static auto RegisterUserPasses( PipelineContext &context, UserPassStage stage, FGTextureHandle color ) -> void {
        if ( context.mKey.mUserShaders.mPasses == 0 ) {
            return;
        }

        auto &state{ context.mState };
        const auto *rays{ context.mKey.mPathTracing ? &state.mPathTracing->GetRayTracingModule() : state.mRayTracingPass.get() };
        state.mUserShaders.RegisterPasses( context.mGraph, stage, color, rays );
    }

    // After the scene for tracing is built, so that a pass can trace it for lighting to come.
    static auto RegisterUserPassesBeforeLighting( PipelineContext &context ) -> void {
        RegisterUserPasses( context, UserPassStage::eBeforeLighting, {} );
    }

    static auto RegisterUserPassesAfterDepthOfField( PipelineContext &context ) -> void {
        RegisterUserPasses( context, UserPassStage::eAfterDepthOfField, context.mGraph.GetData<DepthOfFieldModuleInfo>().mColor );
    }

    static auto RegisterTransparencyGrid( PipelineContext &context ) -> void {
        auto &state{ context.mState };
        auto &transparency{ state.mTransparencyModule };
        transparency.RegisterClear( context.mGraph );

        if ( !transparency.IsOrderIndependent() ) {
            return;
        }

        for ( const auto stage: { kTransparencyStageOccupancy, kTransparencyStageSplat } ) {
            transparency.RegisterMeshes( context.mGraph, stage );
            RegisterViewFeatures( context, ViewFeatureStage::eTransparencyGrid, stage );
            state.mHairModule.RegisterTransparency( context.mGraph, stage );

            if ( stage == kTransparencyStageOccupancy ) {
                transparency.RegisterWarp( context.mGraph );
            }
        }

        transparency.RegisterIntegrate( context.mGraph );
    }

    static auto RegisterShadows( PipelineContext &context ) -> void {
        if ( context.mKey.mFog || context.mKey.mSmoke ) {
            context.mState.mAir.RegisterShadow( context.mGraph );
        }

        context.mState.mSunShadows.CreateLayers( context.mGraph, context.mKey.mSunRays );
        context.mState.mShadowMapping.RegisterUploadPass( context.mGraph );
        context.mState.mShadowMapping.RegisterShadowMaps( context.mGraph, rhi::GetRenderDimensions( context.mKey.mResolution ) );
        context.mState.mTerrainModule.RegisterTerrainShadows( context.mGraph );
        context.mState.mGrassModule.RegisterGrassShadows( context.mGraph );
        context.mState.mHairModule.RegisterHairShadows( context.mGraph );
        context.mState.mHairModule.RegisterHairLocalShadows( context.mGraph );
    }

    // Before anything looks up where it was: temporal anti-aliasing, motion blur and traced shadows.
    static auto RegisterLastFrame( PipelineContext &context ) -> void {
        if ( context.mKey.mTemporal || context.mKey.mMotionBlur || context.mKey.mSunRays ) {
            context.mState.mTemporal.RegisterFrameUpload( context.mGraph );
        }
    }

    // How much of the suns every pixel sees, once every map is drawn and the scene for rays is built.
    static auto RegisterSunShadows( PipelineContext &context ) -> void {
        context.mState.mSunShadows.RegisterPasses( context.mGraph, context.mKey.mSunRays ? context.mState.mRayTracingPass.get() : nullptr );
    }

    static auto RegisterCloudLighting( PipelineContext &context ) -> void {
        if ( context.mKey.mCloudLighting ) {
            context.mState.mCloudsModule.RegisterMeshLighting( context.mGraph );
            context.mState.mCloudsModule.RegisterLightingPasses( context.mGraph );
        }
    }

    static auto RegisterFeatureSimulation( PipelineContext &context ) -> void {
        RegisterViewFeatures( context, ViewFeatureStage::eSimulation );
    }

    // After everything the actor drawers read ( terrain patches, water surfaces, hair ).
    static auto RegisterSelection( PipelineContext &context ) -> void {
        if ( IsAskedFor( context, SceneRendererFlagsBits::EnablePicking ) ) {
            context.mState.mMousePickingModule.RegisterSelectionBuffer( context.mGraph );
        }
    }


    // Screen-space AO reads the resolved G-buffer before lighting. Each method publishes
    // one visibility texture, which ray-traced AO can replace; none publishes nothing.
    static auto RegisterAmbientOcclusion( PipelineContext &context ) -> void {
        switch ( context.mKey.mAmbientOcclusion ) {
            case AmbientOcclusionMethod::eSsao: {
                context.mState.mPostEffectsPasses.RegisterSsao( context.mGraph );
                break;
            }
            case AmbientOcclusionMethod::eCortao: {
                context.mState.mPostEffectsPasses.RegisterCortao( context.mGraph );
                break;
            }
            case AmbientOcclusionMethod::eGtao: {
                context.mState.mPostEffectsPasses.RegisterGtao( context.mGraph );
                break;
            }
            case AmbientOcclusionMethod::eNone: {
                break;
            }
        }
    }

    static auto RegisterAtmosphereLuts( PipelineContext &context ) -> void {
        auto &atmosphere{ context.mState.mAtmosModule };
        atmosphere.RegisterParameterUpload( context.mGraph );
        atmosphere.RegisterTransmittance( context.mGraph );
        atmosphere.RegisterMultipleScattering( context.mGraph );
        atmosphere.RegisterSkyView( context.mGraph );
        atmosphere.RegisterEnvironment( context.mGraph );
    }

    static auto RegisterAerialPerspective( PipelineContext &context ) -> void {
        context.mState.mAtmosModule.RegisterAerialPerspective( context.mGraph );
    }

    // Hybrid ray-traced shadows, reflections, GI and AO over raster shading.
    static auto RegisterRayTracedLighting( PipelineContext &context ) -> void {
        auto *rayTracing{ context.mState.mRayTracingPass.get() };

        if ( !rayTracing ) {
            return;
        }

        rayTracing->SetHalfResolutionIndirect( context.mKey.mHalfResolutionIndirect );
        rayTracing->SetRestirEnabled( context.mKey.mRestirDirect, context.mKey.mRestirIndirect, false );
        rayTracing->SetRadianceCacheEnabled( context.mKey.mRadianceCache );
        rayTracing->SetLightChangeEnabled( context.mKey.mLightChange );
        rayTracing->SetProbeBakeEnabled( context.mKey.mProbeBake );
        rayTracing->SetAmbientVolumeEnabled( context.mKey.mIndirectLighting == IndirectLighting::eRayTraced );
        rayTracing->RegisterUploadPass( context.mGraph );
        rayTracing->RegisterBuildPass( context.mGraph );
        rayTracing->RegisterFramePass( context.mGraph );
        rayTracing->RegisterTracePass( context.mGraph, TracePassOptions{
            .mRayQueryCompute = context.mKey.mRayQueryCompute,
            .mOpenPbrOracle = context.mKey.mOpenPbrOracle,
            .mOcclusion = context.mKey.mTracedOcclusion,
            .mFeatures = context.mKey.mPathFeatures,
        } );
        rayTracing->RegisterHistoryPass( context.mGraph );
        context.mState.mDenoiserModule.RegisterPasses( context.mGraph, *context.mDevice, false );
        rayTracing->RegisterUpscalePass( context.mGraph );
    }

    static auto RegisterSkyboxUpload( PipelineContext &context ) -> void {
        context.mState.mGeometryShading.RegisterSkyboxGeometryUpload( context.mGraph );
    }

    static auto RegisterBrdfLut( PipelineContext &context ) -> void {
        context.mState.mGeometryShading.RegisterBrdfLut( context.mGraph );
    }

    // OpenPBR's energy and fuzz tables, shared by every shading path.
    static auto RegisterOpenPbrTables( PipelineContext &context ) -> void {
        context.mState.mOpenPbrTables.RegisterPasses( context.mGraph );
    }

    static auto RegisterSkyboxFiltering( PipelineContext &context ) -> void {
        auto &shading{ context.mState.mGeometryShading };
        shading.RegisterSkyboxProjection( context.mGraph );
        shading.RegisterSkyboxMipmaps( context.mGraph );
        shading.RegisterPrefilter( context.mGraph );
        shading.RegisterIrradiance( context.mGraph );
    }

    static auto RegisterSkyboxRender( PipelineContext &context ) -> void {
        context.mState.mGeometryShading.RegisterSkyboxRender( context.mGraph );
    }

    static auto RegisterReflectionTargets( PipelineContext &context ) -> void {
        if ( context.mKey.mScreenSpaceReflections ) {
            context.mState.mIndirectIlluminationModule.SetSettings( context.mSettings.mScreenSpaceReflections );
            context.mState.mIndirectIlluminationModule.RegisterSurfaceTargets( context.mGraph, context.mKey.mMultisampling );
        }
    }

    static auto RegisterShading( PipelineContext &context ) -> void {
        context.mState.mGeometryShading.RegisterShading( context.mGraph );
    }

    static auto RegisterSubsurface( PipelineContext &context ) -> void {
        if ( !context.mKey.mSubsurface ) {
            return;
        }

        auto &subsurface{ context.mState.mSubsurfaceScattering };
        const auto resolution{ context.mKey.mResolution };
        context.mState.mGeometryShading.RegisterSubsurfaceLighting( context.mGraph );
        subsurface.RegisterScatterPass( context.mGraph, resolution, context.mKey.mTemporal );
        subsurface.RegisterCompositePass( context.mGraph, resolution, context.mKey.mMultisampling );
        subsurface.RegisterStorePass( context.mGraph, resolution, context.mKey.mMultisampling );
    }

    static auto RegisterRasterContours( PipelineContext &context ) -> void {
        context.mState.mGeometryShading.RegisterContours( context.mGraph );
    }

    static auto RegisterBehindHair( PipelineContext &context ) -> void {
        if ( context.mKey.mBehindHair ) {
            context.mState.mGeometryShading.RegisterBehindHair( context.mGraph );
        }
    }

    static auto RegisterPathTracedContours( PipelineContext &context ) -> void {
        context.mState.mGeometryShading.RegisterContours( context.mGraph, false );
    }

    // With MSAA and clear air, glass draws into the multisampled target before the resolve.
    static auto RegisterMultisampledTransparency( PipelineContext &context ) -> void {
        if ( context.mKey.mMultisampling != rhi::Multisampling::eMsaaX1 && !context.mKey.mGlassBehindAir ) {
            context.mState.mGeometryShading.RegisterTransparentPass( context.mGraph );
        }
    }

    static auto RegisterResolve( PipelineContext &context ) -> void {
        context.mState.mPostEffectsPasses.RegisterExposureHistory( context.mGraph );
        context.mState.mGeometryShading.RegisterResolve( context.mGraph );
    }

    static auto RegisterTerrainColor( PipelineContext &context ) -> void {
        context.mState.mTerrainModule.RegisterTerrainRendering( context.mGraph );
        context.mState.mGrassModule.RegisterGrass( context.mGraph );

        if ( !context.IsDeferred() ) {
            context.mState.mImpostorModule.RegisterPasses( context.mGraph );
        }

        // Hair accumulates into the transparency targets. Sorted, it is their only client and is
        // resolved here; order-independent, the resolve waits for meshes and particles.
        context.mState.mHairModule.RegisterHairShading( context.mGraph );
        context.mState.mHairModule.RegisterHair( context.mGraph );

        if ( !context.mState.mTransparencyModule.IsOrderIndependent() ) {
            context.mState.mTransparencyModule.RegisterResolve( context.mGraph );
        }

        context.mState.mHairModule.RegisterHairDepth( context.mGraph );
    }

    static auto RegisterWireframe( PipelineContext &context ) -> void {
        context.mState.mGeometryShading.RegisterWireframe( context.mGraph );
    }

    static auto RegisterAtmosphereComposite( PipelineContext &context ) -> void {
        auto &atmosphere{ context.mState.mAtmosModule };
        atmosphere.RegisterSceneCopy( context.mGraph );
        atmosphere.RegisterComposite( context.mGraph );
        atmosphere.RegisterSun( context.mGraph );
    }

    // Before anything that is blended at its own distance: hair, glass, particles and clouds ask the grid.
    static auto RegisterFogGrid( PipelineContext &context ) -> void {
        if ( context.mKey.mFog ) {
            context.mState.mAir.RegisterGrid( context.mGraph );
        }

        // The grid is what lies in front of smoke.
        if ( context.mKey.mSmoke ) {
            context.mState.mAir.RegisterSmoke( context.mGraph );
        }
    }

    static auto RegisterFogShafts( PipelineContext &context ) -> void {
        if ( context.mKey.mFog ) {
            context.mState.mAir.RegisterShafts( context.mGraph );
        }
    }

    // With MSAA the finished picture is spread over every sample again, and glass follows before a second resolve.
    static auto RegisterFog( PipelineContext &context ) -> void {
        if ( context.mKey.mFog || context.mKey.mSmoke ) {
            context.mState.mAir.RegisterComposite( context.mGraph );
        }

        if ( context.mKey.mGlassBehindAir ) {
            context.mState.mAir.RegisterMultisample( context.mGraph, context.mKey.mMultisampling );
            context.mState.mGeometryShading.RegisterTransparentPass( context.mGraph );
            context.mState.mGeometryShading.RegisterResolve( context.mGraph, true );
        }
    }

    static auto RegisterCloudView( PipelineContext &context ) -> void {
        if ( context.mKey.mCloudVolumes ) {
            context.mState.mCloudsModule.RegisterViewPasses( context.mGraph );
        }
    }

    // Traced after the fog branch's final resolve, so a later resolve cannot overwrite reflections.
    static auto RegisterReflections( PipelineContext &context ) -> void {
        if ( context.mKey.mScreenSpaceReflections ) {
            context.mState.mIndirectIlluminationModule.RegisterPasses( context.mGraph, context.mKey.mMultisampling );
        }
    }

    static auto RegisterWorldText( PipelineContext &context ) -> void {
        auto &text{ context.mState.mTextRendering };
        text.RegisterUpload( context.mGraph );
        text.RegisterWorldText( context.mGraph );
    }

    // Water needs linear scene radiance and depth for reflections and refraction, so it is
    // composited before tone mapping ( outside the tracer and denoiser histories ). World text writes
    // no depth: drawn before the surface, the water would cover the text in front of it.
    static auto RegisterWaterAndWorldText( PipelineContext &context ) -> void {
        auto &state{ context.mState };
        auto &water{ state.mWaterSimulation };
        auto &text{ state.mTextRendering };

        water.GetRefraction().RegisterPasses( context.mGraph,
            state.mGeometryShading, state.mTerrainModule, context.mKey.mWaterRefractionPlanes );
        water.RegisterSimulation( context.mGraph );
        water.RegisterSceneCopy( context.mGraph );
        text.RegisterUpload( context.mGraph );
        text.RegisterTextBehindWater( context.mGraph, water );
        water.RegisterSurface( context.mGraph );
        text.RegisterWorldText( context.mGraph );
        water.RegisterMedium( context.mGraph );
    }

    // Path tracing traces the water surface, so its simulation runs before the trace.
    static auto RegisterWaterSimulation( PipelineContext &context ) -> void {
        context.mState.mWaterSimulation.RegisterSimulation( context.mGraph );
    }

    // Path tracing traces the water ( RaySurfaceKind::eWater ) instead of drawing the raster
    // plane over it: only the simulation's own history remains to keep.
    static auto RegisterWaterHistory( PipelineContext &context ) -> void {
        context.mState.mWaterSimulation.RegisterCoastHistory( context.mGraph );
    }

    // Without MSAA, glass composites over opaque geometry and world text before tone mapping.
    static auto RegisterTransparency( PipelineContext &context ) -> void {
        if ( context.mKey.mMultisampling == rhi::Multisampling::eMsaaX1 ) {
            context.mState.mGeometryShading.RegisterTransparentPass( context.mGraph );
        }
    }

    // Order-independent: the features' alpha draws ( particle billboards ) are the last client,
    // then the resolve lays every client over the scene, and additive draws add their light
    // dimmed by the grid.
    static auto RegisterFeatureRender( PipelineContext &context ) -> void {
        auto &state{ context.mState };
        RegisterViewFeatures( context, ViewFeatureStage::eRender );

        if ( state.mTransparencyModule.IsOrderIndependent() && context.mGraph.Exists<TransparencyModuleInfo>() ) {
            state.mTransparencyModule.RegisterResolve( context.mGraph );
            RegisterViewFeatures( context, ViewFeatureStage::eAfterTransparencyResolve );
        }

        if ( context.mKey.mUserShaders.mDraws ) {
            state.mUserShaders.RegisterDraws( context.mGraph );
        }

        RegisterUserPasses( context, UserPassStage::eAfterTransparency, context.mGraph.GetData<GeomShadingModuleInfo>().mColorImage );
    }

    static auto RegisterTemporalSource( PipelineContext &context ) -> void {
        if ( context.mKey.mTemporal ) {
            context.mState.mTemporal.RegisterOpaqueCopy( context.mGraph );
        }
    }

    // In front of the lens: depth of field, bloom and everything after them get a still picture.
    static auto RegisterTemporal( PipelineContext &context ) -> void {
        if ( context.mKey.mTemporal || context.mKey.mMotionBlur ) {
            context.mState.mTemporal.RegisterMotionPasses( context.mGraph );
            context.mState.mHairModule.RegisterHairMotion( context.mGraph );
        }

        if ( context.mKey.mTemporal ) {
            context.mState.mTemporal.RegisterPasses( context.mGraph );
            context.mState.mCameraPass.RegisterSteadyCamera( context.mGraph );
        }
    }

    // Path tracing focuses its own lens by it.
    static auto RegisterFocusMeter( PipelineContext &context ) -> void {
        context.mState.mFocusMeter.RegisterPasses( context.mGraph );
    }

    static auto RegisterDepthOfField( PipelineContext &context ) -> void {
        if ( context.mKey.mDepthOfField ) {
            RegisterFocusMeter( context );
        }

        context.mState.mDepthOfFieldModule.RegisterPasses( context.mGraph, context.mKey.mDepthOfField );
    }

    static auto RegisterMotionBlur( PipelineContext &context ) -> void {
        if ( context.mKey.mMotionBlur ) {
            context.mState.mMotionBlur.RegisterPasses( context.mGraph );
        }
    }

    // Behind a denoiser that needs a sharp picture; otherwise the path tracer's own lens has blurred it.
    static auto RegisterPathDepthOfField( PipelineContext &context ) -> void {
        context.mState.mDepthOfFieldModule.RegisterPasses( context.mGraph, context.mKey.mDepthOfField );
    }

    // Glass and particles that chose to stay sharp blend over the blurred picture.
    static auto RegisterAfterDepthOfField( PipelineContext &context ) -> void {
        context.mState.mGeometryShading.RegisterAfterDepthOfField( context.mGraph );
        RegisterViewFeatures( context, ViewFeatureStage::eAfterDepthOfField );
    }

    static auto RegisterColorGradient( PipelineContext &context ) -> void {
        context.mState.mTonemapModule.RegisterColorGradientPass( context.mGraph );
    }

    static auto RegisterPathTracing( PipelineContext &context ) -> void {
        auto &tracing{ context.mState.mPathTracing->GetRayTracingModule() };
        tracing.SetRestirEnabled( context.mKey.mRestirDirect, context.mKey.mRestirIndirect, context.mKey.mRestirPaths );
        tracing.SetRadianceCacheEnabled( context.mKey.mRadianceCache );
        tracing.SetPathGuidingEnabled( context.mKey.mPathGuiding );
        tracing.SetLightChangeEnabled( context.mKey.mLightChange );
        tracing.RegisterUploadPass( context.mGraph );
        tracing.RegisterBuildPass( context.mGraph );
        tracing.RegisterFramePass( context.mGraph );
        tracing.RegisterTracePass( context.mGraph, TracePassOptions{
            .mPathTracing = true,
            .mRayQueryCompute = context.mKey.mRayQueryCompute,
            .mOpenPbrOracle = context.mKey.mOpenPbrOracle,
            .mAovs = context.mKey.mPathAovs,
            .mAdaptiveSampling = context.mKey.mAdaptiveSampling,
            .mOcclusion = context.mKey.mTracedOcclusion,
            .mFeatures = context.mKey.mPathFeatures,
        } );
        tracing.RegisterHistoryPass( context.mGraph );
        context.mState.mDenoiserModule.RegisterPasses( context.mGraph, *context.mDevice, true );
    }

    static auto GetReferenceFormat( const rhi::Format format ) -> ReferenceCaptureFormat {
        return format == rhi::Format::eRGBA32_FLOAT ? ReferenceCaptureFormat::eRgba32Float : ReferenceCaptureFormat::eRgba16Float;
    }

    // Reads the accumulation back for reference renders ( ISceneCapture::RequestReferenceCapture ), or what the
    // denoiser made of it when one runs: that is how denoisers are measured.
    static auto RegisterReferenceCapture( PipelineContext &context ) -> void {
        if ( !IsAskedFor( context, SceneRendererFlagsBits::EnableCaptures ) ) {
            return;
        }

        const auto &tracing{ context.mState.mPathTracing->GetRayTracingModule() };
        const auto light{ GetReferenceFormat( context.mGraph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat ) };
        const auto aovs{ context.mKey.mPathAovs ? tracing.GetAovs() : PathAovs{} };

        if ( context.mKey.mDenoiser ) {
            context.mState.mReferenceCapture.RegisterCapture( context.mGraph, context.mState.mDenoiserModule.GetOutput(),
                rhi::GetRenderDimensions( context.mState.mTargetResolution ), light, aovs );
            return;
        }

        context.mState.mReferenceCapture.RegisterCapture( context.mGraph, tracing.GetAccumulation(), context.mState.mTraceDimensions,
            ReferenceCaptureFormat::eRgba32Float, aovs );
    }

    // Raster's counterpart: the resolved HDR scene colour once every surface, volume and particle
    // is in and depth of field has blurred it, as the path tracer's lens does, before post effects
    // and tone mapping, at the render size.
    static auto RegisterRasterReferenceCapture( PipelineContext &context ) -> void {
        if ( !IsAskedFor( context, SceneRendererFlagsBits::EnableCaptures ) ) {
            return;
        }

        context.mState.mReferenceCapture.RegisterCapture( context.mGraph, context.mGraph.GetData<DepthOfFieldModuleInfo>().mColor,
            rhi::GetRenderDimensions( context.mState.mTargetResolution ), GetReferenceFormat( context.mGraph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat ) );
    }

    // Shared surface passes draw into a disposable HDR composite, never into the progressive
    // reference or the denoiser history: bloom and exposure see text and particles, while
    // temporal filtering sees only traced light. Terrain, water and near grass are traced
    // ( RaySurfaceKind ), so no raster terrain, water or grass is composited.
    static auto RegisterPathComposite( PipelineContext &context ) -> void {
        context.mState.mPathTracing->RegisterSceneComposite( context.mGraph,
            context.mState.mDenoiserModule.GetOutput(), context.mKey.mResolution );
    }

    // On the picture that the engine's own adjustments of the stage left.
    static auto RegisterUserEffects( PipelineContext &context, material::PostProcessStage stage ) -> void {
        if ( !context.mKey.mUserShaders.mEffects ) {
            return;
        }

        const auto &post{ context.mGraph.GetData<PostProcessModuleInfo>() };
        const auto &info{ stage == material::PostProcessStage::eBeforeToneMapping ? post.mBeforeToneMapping : post.mAfterToneMapping };
        context.mState.mUserShaders.RegisterEffects( context.mGraph, stage, info.mColorImage );
    }

    static auto RegisterRasterHdrEffects( PipelineContext &context ) -> void {
        auto &post{ context.mState.mPostEffectsPasses };
        post.RegisterPostProcess( context.mGraph, material::PostProcessStage::eBeforeToneMapping );
        RegisterUserEffects( context, material::PostProcessStage::eBeforeToneMapping );
        post.RegisterBloom( context.mGraph,
            context.mGraph.GetData<PostProcessModuleInfo>().mBeforeToneMapping.mColorImage,
            context.mGraph.GetData<PrepassModuleInfo>().mGBufferEmissiveTarget );
        const auto sceneColor{ context.mGraph.GetData<DepthOfFieldModuleInfo>().mColor };
        post.RegisterEyeAdaptationPass( context.mGraph, sceneColor );
        context.mState.mLightMeter.RegisterPasses( context.mGraph, rhi::GetRenderDimensions( context.mState.mTargetResolution ), sceneColor,
            context.mGraph.GetData<PrepassModuleInfo>().mGBufferColorTarget );
    }

    static auto RegisterPathTracedHdrEffects( PipelineContext &context ) -> void {
        auto &post{ context.mState.mPostEffectsPasses };
        const auto sceneColor{ context.mGraph.GetData<DepthOfFieldModuleInfo>().mColor };
        post.RegisterPostProcess( context.mGraph, material::PostProcessStage::eBeforeToneMapping, sceneColor );
        RegisterUserEffects( context, material::PostProcessStage::eBeforeToneMapping );
        post.RegisterBloom( context.mGraph, context.mGraph.GetData<PostProcessModuleInfo>().mBeforeToneMapping.mColorImage );
        post.RegisterEyeAdaptationPass( context.mGraph, sceneColor );
        context.mState.mLightMeter.RegisterPasses( context.mGraph, rhi::GetRenderDimensions( context.mState.mTargetResolution ), sceneColor );
    }

    static auto RegisterTonemap( PipelineContext &context ) -> void {
        context.mState.mLocalExposure.RegisterPasses( context.mGraph, rhi::GetRenderDimensions( context.mState.mTargetResolution ),
            context.mGraph.GetData<PostProcessModuleInfo>().mBeforeToneMapping.mColorImage );
        context.mState.mTonemapModule.RegisterTonemapPass( context.mGraph, context.mKey.mDisplayEncoding );
    }

    static auto RegisterSmaa( PipelineContext &context ) -> void {
        if ( context.mKey.mSmaa ) {
            context.mState.mSmaa.RegisterPasses( context.mGraph, context.mKey.mDisplayEncoding );
        }
    }

    static auto RegisterInfiniteGrid( PipelineContext &context ) -> void {
        if ( IsAskedFor( context, SceneRendererFlagsBits::EnableEditorOverlays ) ) {
            context.mState.mPostEffectsPasses.RegisterInfiniteGrid( context.mGraph );
        }
    }

    static auto RegisterDisplayEffects( PipelineContext &context ) -> void {
        auto &display{ context.mState.mDisplayEffectsModule };
        display.RegisterVignetteShapeRenderPass( context.mGraph );
        display.RegisterVignetteShapeCompositePass( context.mGraph );
    }

    // Display-space material effects finish the image after camera compositing.
    static auto RegisterDisplayPostProcess( PipelineContext &context ) -> void {
        context.mState.mPostEffectsPasses.RegisterPostProcess( context.mGraph, material::PostProcessStage::eAfterToneMapping );
        RegisterUserEffects( context, material::PostProcessStage::eAfterToneMapping );
        RegisterUserPasses( context, UserPassStage::eAfterToneMapping, context.mGraph.GetData<PostProcessModuleInfo>().mAfterToneMapping.mColorImage );
    }

    static auto PublishPathTracedOutput( PipelineContext &context ) -> void {
        context.mGraph.GetOrCreate<PathTracingInfo>().mOutput =
            context.mGraph.GetData<PostProcessModuleInfo>().mAfterToneMapping.mColorImage;
    }

    static auto RegisterImageBlit( PipelineContext &context ) -> void {
        context.mState.mHelperModule.RegisterImageBlitPass( context.mGraph );
    }

    // Output selection, so wireframe, G-buffer and depth previews can replace the image.
    static auto RegisterPresentation( PipelineContext &context ) -> void {
        context.mState.mDebugPasses.RegisterOverdrawDebugView( context.mGraph );
        context.mState.mDebugPasses.RegisterMeshletDebugView( context.mGraph );
        context.mState.mPresentationModule.RegisterFullQuadRender( context.mGraph );
        context.mState.mReflectionProbeModule.RegisterDebugOverlay( context.mGraph );
    }

    // Over the final image, so atmosphere and fog cannot cover them: the scene's outlines, then
    // the editor's selection.
    static auto RegisterOutlines( PipelineContext &context ) -> void {
        const auto draw{ [&context]( OutlineModule &outlines ) {
            outlines.RegisterMasks( context.mGraph, context.GetMultisampling() );
            outlines.RegisterOverlay( context.mGraph );
        } };

        draw( context.mState.mSceneOutlines );

        if ( IsAskedFor( context, SceneRendererFlagsBits::EnableEditorOverlays ) ) {
            draw( context.mState.mSelectionOutline );
        }

        if ( IsAskedFor( context, SceneRendererFlagsBits::EnablePicking ) ) {
            context.mState.mMousePickingModule.RegisterDropHover( context.mGraph );
        }
    }

    static auto RegisterDebugOverlays( PipelineContext &context ) -> void {
        context.mState.mDebugOverlayModule.RegisterPhysicsDebugger( context.mGraph );
        context.mState.mDebugOverlayModule.RegisterSceneVolumes( context.mGraph );
        context.mState.mDebugPasses.RegisterArmaturePass( context.mGraph );
    }

    // Screen text and GUI stay overlays on whichever image is selected; game UI documents
    // draw over both.
    static auto RegisterGui( PipelineContext &context ) -> void {
        context.mState.mGuiModule.RegisterUploadPass( context.mGraph );
        context.mState.mGuiModule.RegisterRenderPass( context.mGraph );
        context.mState.mTextRendering.RegisterScreenText( context.mGraph );
        context.mState.mGameUiModule.RegisterUploadPass( context.mGraph );
        context.mState.mGameUiModule.RegisterRenderPass( context.mGraph, context.mGraph.GetData<PresentationPassData>().mColorImage,
            context.mGraph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, context.mKey.mGameUiLayers );
    }

    static auto RegisterVideoMaterials( PipelineContext &context ) -> void {
        context.mState.mMediaPlayer.RegisterMaterialConsumers( context.mGraph );
    }

    // After presentation and before the info overlay: captures show the scene without statistics.
    static auto RegisterCapture( PipelineContext &context ) -> void {
        if ( IsAskedFor( context, SceneRendererFlagsBits::EnableCaptures ) ) {
            context.mState.mCaptureModule.RegisterCapture( context.mGraph );
        }
    }

    static auto RegisterOverlays( PipelineContext &context ) -> void {
        if ( context.mKey.mOverlays ) {
            context.mState.mOverlayModule.RegisterPasses( context.mGraph );
        }
    }

    static auto RegisterPresentationTransition( PipelineContext &context ) -> void {
        context.mState.mPresentationModule.RegisterTransition( context.mGraph, context.mKey.mRayTracingPipelines );

        if ( context.mKey.mSceneRadianceOutput ) {
            context.mState.mPresentationModule.RegisterRadianceExport( context.mGraph );
        }
    }

    // The raster pipeline, in registration order. Passes writing the same target run in
    // this order, so it changes only together with a GPU check.
    static constexpr PipelineStep kRasterPipeline[]{
        RegisterVideoDecode,
        RegisterVolumeUpload,
        RegisterProceduralNoise,
        RegisterTerrainGeneration,
        RegisterCloudModel,
        RegisterGraphTests,
        RegisterHairPreparation,
        RegisterTransparencyResources,
        RegisterDecalResources,
        RegisterReflectionProbeResources,
        RegisterAmbientLight,
        RegisterAir,
        RegisterWeatherResources,
        RegisterCamera,
        RegisterSceneGeometry,
        RegisterDepthPrepass,
        RegisterOcclusionCulling,
        RegisterWeatherMaps,
        RegisterGBuffer,
        RegisterUserShaders,
        RegisterTextureRequests,
        RegisterTerrainSurface,
        RegisterDecalBuffer,
        RegisterOpenPbrTables,
        RegisterSurfaces,
        RegisterShadows,
        RegisterCloudLighting,
        RegisterFeatureSimulation,
        RegisterAmbientOcclusion,
        RegisterAtmosphereLuts,
        RegisterAerialPerspective,
        RegisterLastFrame,
        RegisterRayTracedLighting,
        RegisterSunShadows,
        RegisterSkyboxUpload,
        RegisterBrdfLut,
        RegisterSkyboxFiltering,
        RegisterSkyboxRender,
        RegisterReflectionTargets,
        RegisterUserPassesBeforeLighting,
        RegisterShading,
        RegisterSubsurface,
        RegisterBehindHair,
        RegisterRasterContours,
        RegisterMultisampledTransparency,
        RegisterResolve,
        RegisterTransparencyGrid,
        RegisterFogGrid,
        RegisterTerrainColor,
        RegisterWireframe,
        RegisterFogShafts,
        RegisterAtmosphereComposite,
        RegisterFog,
        RegisterCloudView,
        RegisterReflections,
        RegisterTemporalSource,
        RegisterWaterAndWorldText,
        RegisterTransparency,
        RegisterPrecipitation,
        RegisterFeatureRender,
        RegisterTemporal,
        RegisterDepthOfField,
        RegisterMotionBlur,
        RegisterAfterDepthOfField,
        RegisterUserPassesAfterDepthOfField,
        RegisterRasterReferenceCapture,
        RegisterLensDrops,
        RegisterColorGradient,
        RegisterRasterHdrEffects,
        RegisterTonemap,
        RegisterSmaa,
        RegisterInfiniteGrid,
        RegisterDisplayEffects,
        RegisterDisplayPostProcess,
        RegisterImageBlit,
        RegisterPresentation,
        RegisterSelection,
        RegisterOutlines,
        RegisterDebugOverlays,
        RegisterGui,
        RegisterVideoMaterials,
        RegisterCapture,
        RegisterOverlays,
        RegisterPresentationTransition,
    };

    // The path-tracing pipeline: the same steps, with the lighting stage traced. Geometry
    // and depth stay at viewport resolution for picking, diagnostics and the raster-lit
    // terrain, grass and water, which use the same lights, shadows and sky.
    static constexpr PipelineStep kPathTracingPipeline[]{
        RegisterVideoDecode,
        RegisterVolumeUpload,
        RegisterProceduralNoise,
        RegisterHairPreparation,
        RegisterDecalResources,
        RegisterWeatherResources,
        RegisterCamera,
        RegisterSceneGeometry,
        RegisterDepthPrepass,
        RegisterWeatherMaps,
        RegisterGBuffer,
        RegisterUserShaders,
        RegisterTextureRequests,
        RegisterTerrainGeneration,
        RegisterCloudModel,
        RegisterTerrainSurface,
        RegisterAtmosphereLuts,
        RegisterBrdfLut,
        RegisterOpenPbrTables,
        RegisterSkyboxUpload,
        RegisterSkyboxFiltering,
        RegisterShadows,
        RegisterSunShadows,
        RegisterCloudLighting,
        RegisterFeatureSimulation,
        RegisterWaterSimulation,
        RegisterPathTracing,
        RegisterFocusMeter,
        RegisterReferenceCapture,
        RegisterUserPassesBeforeLighting,
        RegisterPathComposite,
        RegisterPathTracedContours,
        RegisterWorldText,
        RegisterWaterHistory,
        RegisterPrecipitation,
        RegisterFeatureRender,
        RegisterWireframe,
        RegisterPathDepthOfField,
        RegisterUserPassesAfterDepthOfField,
        RegisterLensDrops,
        RegisterPathTracedHdrEffects,
        RegisterTonemap,
        RegisterInfiniteGrid,
        RegisterDisplayEffects,
        RegisterDisplayPostProcess,
        PublishPathTracedOutput,
        RegisterPresentation,
        RegisterSelection,
        RegisterOutlines,
        RegisterGui,
        RegisterDebugOverlays,
        RegisterVideoMaterials,
        RegisterCapture,
        RegisterOverlays,
        RegisterPresentationTransition,
    };

    static auto IsAsyncComputeCandidate( const FGPass &pass ) -> bool {
        // Copies run on the compute queue too, so a history copy need not pin its chain to graphics.
        if ( !IsComputeQueuePass( pass.mType ) ) {
            return false;
        }

        const eastl::string_view name{ pass.mName.data(), pass.mName.size() };

        for ( const auto prefix: kAsyncComputePassPrefixes ) {
            if ( name.size() >= prefix.size() && name.substr( 0, prefix.size() ) == prefix ) {
                return true;
            }
        }

        return false;
    }

    // Images read outside the graph. Everything else runs only if it feeds one of them.
    static auto MarkGraphOutputs( FrameGraph &graph ) -> void {
        if ( graph.Exists<PresentationPassData>() ) {
            graph.MarkOutput( graph.GetData<PresentationPassData>().mColorImage );
        }

        // The ray tracers sample the atmosphere LUTs through native handles ( GetTexture ),
        // not graph declarations.
        if ( graph.Exists<AtmosphereModuleInfo>() ) {
            const auto &atmosphere{ graph.GetData<AtmosphereModuleInfo>() };
            graph.MarkOutput( atmosphere.mTransmittance );
            graph.MarkOutput( atmosphere.mMultipleScattering );
            graph.MarkOutput( atmosphere.mSkyView );
        }

        graph.ForEachPass( [&graph]( const FGPass &pass ) {
            if ( IsAsyncComputeCandidate( pass ) ) {
                graph.SetPassQueue( pass.mName, rhi::QueueType::eCompute );
            }
        } );
    }

    // What stays for the life of the graph.
    static auto ConfigureModules( WorldViewState &state, const SceneRenderSettings &settings ) -> void {
        const auto &key{ state.mKey };

        state.mGeometryManagement.Configure( key );
        state.mGeometryShading.Configure( key );
        state.mRenderPrepass.Configure( key );
        state.mShadowMapping.Configure( key );
        state.mSunShadows.Configure( key );
        state.mTransparencyModule.Configure( key );
        state.mPostEffectsPasses.Configure( key, settings.mAmbientOcclusion );

        state.mSceneOutlines.Configure( key );
        state.mSelectionOutline.Configure( key );
        state.mDebugPasses.Configure( key );
    }

    auto RegisterForwardPipeline( WorldViewState &state, const SceneRenderSettings &settings, rhi::IGpuDevice *device ) -> void {
        MKT_BEGIN_PROFILER();

        ConfigureModules( state, settings );

        PipelineContext context{
            .mState = state,
            .mGraph = *state.mFrameGraph,
            .mKey = state.mKey,
            .mSettings = settings,
            .mDevice = device,
        };

        const eastl::span<const PipelineStep> steps{ state.mKey.mPathTracing
            ? eastl::span<const PipelineStep>{ kPathTracingPipeline }
            : eastl::span<const PipelineStep>{ kRasterPipeline } };

        for ( const auto registerPasses: steps ) {
            registerPasses( context );
        }

        MarkGraphOutputs( context.mGraph );
    }

    // =================================================
    // Preparing
    // =================================================

    // Passes that draw meshes; armature-only mode hides them and restores each one's state after.
    // The view features add theirs ( IViewFeature::GetSurfacePasses ).
    static constexpr eastl::array<core::cstr, 7> kSurfacePasses{
        "Terrain_RenderGeometry", "Terrain_Surface", "WaterSimulation_Render", "Grass_Render", "Hair_Render", "Hair_Splat", "Hair_Depth"
    };

    static constexpr core::cstr kWireframePass{ "WireframePass" };
    static constexpr core::cstr kInfiniteGridPass{ "InfiniteGrid" };
    static constexpr core::cstr kPrefilterPass{ "PrefilterPass" };
    static constexpr core::cstr kIrradiancePass{ "IrradiancePass" };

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

    static auto PrepareSkybox( WorldViewState &state, material::MaterialHandle material ) -> void {
        MKT_BEGIN_PROFILER();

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

    static auto GetSkyboxFaces( const WorldViewState &state ) -> eastl::array<rhi::TextureHandle, 6> {
        eastl::array<rhi::TextureHandle, 6> textures{};

        if ( state.mSkyboxType == material::SkyboxType::eCubeFaces ) {
            constexpr material::SkyboxFace faces[]{ material::SkyboxFace::eRight, material::SkyboxFace::eLeft,
                material::SkyboxFace::eTop, material::SkyboxFace::eBottom, material::SkyboxFace::eBack, material::SkyboxFace::eFront };

            for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                textures[face] = state.mSkyboxTextures[static_cast<core::usize>( faces[face] )];
            }
        }

        return textures;
    }

    // The view itself. Temporal anti-aliasing moves the film a little in each frame, which everything drawn afterwards has to know.
    static auto PrepareCamera( WorldViewState &state, const ViewFrame &frame ) -> void {
        state.mTemporal.Prepare( frame );
        state.mCameraPass.Prepare( frame, state.mTemporal );

        state.mFocusMeter.Prepare( frame );
        state.mLightMeter.Prepare( frame );
        state.mDepthOfFieldModule.Prepare( frame );
        state.mMotionBlur.Prepare( frame );
        state.mTonemapModule.Prepare( frame );
        state.mDisplayEffectsModule.Prepare( frame );
        state.mPresentationModule.Prepare( frame );
    }

    // What the scene is made of, and what it is lit by.
    static auto PrepareScene( WorldViewState &state, const ViewFrame &frame ) -> void {
        state.mGeometryManagement.Prepare( frame, state.mTemporal );
        state.mTextureRequests.Prepare( frame );

        state.mTerrainModule.Prepare( frame );
        state.mGrassModule.Prepare( frame, state.mTerrainModule );
        state.mImpostorModule.Prepare( frame );
        state.mHairModule.Prepare( frame );
        state.mWaterSimulation.Prepare( frame );
        state.mDecalModule.Prepare( frame );
        state.mTransparencyModule.Prepare( frame );
        state.mSubsurfaceScattering.Prepare( frame );

        for ( const auto &feature: state.mFeatures ) {
            feature->Prepare( frame );
        }

        state.mShadowMapping.Prepare( frame, state.mHairModule );
        state.mSunShadows.Prepare( frame );
        state.mAmbientLight.Prepare( frame.mWorld, frame.mCamera );
        state.mReflectionProbeModule.Prepare( frame );

        state.mRenderPrepass.Prepare( frame, state.mPostEffectsPasses );
        state.mGeometryShading.Prepare( frame );
        PrepareSkybox( state, frame.mEnvironment.mSkybox );
    }

    // The world's own graph prepares first: this view imports the storages it sizes.
    static auto PrepareWorldGraph( WorldViewState &state, const ViewFrame &frame ) -> void {
        for ( const auto &feature: state.mFeatures ) {
            feature->PrepareWorldGraph();
        }

        if ( auto *shaders{ frame.mWorld ? frame.mWorld->GetRenderState()->FindExtension<UserShaderWorld>() : nullptr } ) {
            shaders->PrepareWorldGraph();
        }

        state.mHairModule.PrepareWorldGraph();
        state.mWaterSimulation.PrepareWorldGraph();
        state.mVolumeModule.PrepareWorldGraph( frame.mWorld, frame.mIndex );
        state.mGeometryManagement.PrepareWorldGraph( frame.mIndex );

        for ( const auto &feature: state.mFeatures ) {
            feature->PrepareFrame( *state.mFrameGraph );
        }

        state.mFrameGraph->PrepareResources( [&state]( FGResourcePreparationContext &context, core::Blackboard &blackboard ) {
            state.mGeometryManagement.PrepareWorld( context, blackboard );
        } );

        state.mRenderPrepass.PrepareLights();

        // The lights are known now, so their maps can be.
        state.mFrameGraph->PrepareResources( [&state]( FGResourcePreparationContext &context, core::Blackboard &blackboard ) {
            if ( const auto *shadows{ blackboard.TryGet<ShadowMapInfo>() } ) {
                state.mShadowMapping.PrepareMaps( context, *shadows );
                state.mSunShadows.PrepareImages( context, blackboard );
            }
        } );
    }

    // Clouds, and who lights the scene from around it: the atmosphere or the skybox.
    static auto PrepareSky( WorldViewState &state, const ViewFrame &frame, const bool atmosphereChanged ) -> void {
        auto &graph{ *state.mFrameGraph };
        const bool atmosphereEnabled{ state.mAtmosModule.IsEnabled() };

        if ( state.mKey.mCloudVolumes ) {
            state.mCloudsModule.Prepare( frame, state.mAtmosModule );
        }

        state.mGeometryShading.SetAtmosphereEnabled( atmosphereEnabled );

        if ( atmosphereEnabled ) {
            // The atmosphere owns image-based lighting until the source changes back:
            // never project an unrelated panorama over its generated cubemap.
            state.mGeometryShading.SetSkyboxPassesEnabled( graph, false );
            SetPassEnabled( graph, kPrefilterPass, atmosphereChanged );
            SetPassEnabled( graph, kIrradiancePass, atmosphereChanged );
        }
        else if ( atmosphereChanged ) {
            // Both sources share the filtered targets: restore the map after leaving the
            // atmosphere, even if its asset did not change.
            state.mSkyboxStateInitialized = false;
            PrepareSkybox( state, state.mSkyboxMaterial );
        }
    }

    static auto GetRaySurroundings( const WorldViewState &state ) -> RayTracingSurroundings {
        const auto &graph{ *state.mFrameGraph };
        const auto &sky{ graph.GetData<AtmosphereModuleInfo>() };

        return RayTracingSurroundings{
            .mAtmosphere = state.mAtmosModule.IsEnabled() ? MKT_ADDRESSOF( state.mAtmosModule.GetData() ) : nullptr,
            .mAtmosphereTextures = { graph.GetTexture( sky.mTransmittance ), graph.GetTexture( sky.mMultipleScattering ), graph.GetTexture( sky.mSkyView ) },
            .mPanorama = state.mSkyboxType == material::SkyboxType::eEquirectangular ? state.mSkyboxTextures[0] : rhi::TextureHandle::CreateEmpty(),
            .mFaces = GetSkyboxFaces( state ),
            .mVolumeCount = state.mVolumeModule.GetCount(),
            .mIsSceneRequired = state.mUserShaders.NeedsRays(),
        };
    }

    static auto PrepareRasterLight( WorldViewState &state, const ViewFrame &frame, const bool volumesChanged ) -> void {
        state.mIndirectIlluminationModule.Prepare( frame, state.mTemporal );
        const bool atmosphereChanged{ state.mAtmosModule.Prepare( frame, *state.mFrameGraph ) };

        if ( auto *rays{ state.mRayTracingPass.get() } ) {
            auto surroundings{ GetRaySurroundings( state ) };
            surroundings.mHasChanged = volumesChanged;

            rays->Prepare( frame, state.mTemporal, surroundings );
            state.mDenoiserModule.Prepare( frame, state.mTemporal, *rays );
        }

        PrepareSky( state, frame, atmosphereChanged );
        state.mAir.Prepare( frame, state.mAtmosModule, state.mVolumeModule );
    }

    static auto PreparePathTracing( WorldViewState &state, const ViewFrame &frame, const bool volumesChanged ) -> void {
        const bool atmosphereChanged{ state.mAtmosModule.Prepare( frame, *state.mFrameGraph ) };
        PrepareSky( state, frame, atmosphereChanged );

        auto surroundings{ GetRaySurroundings( state ) };

        // A picture that gathers for long has to start again on other ground.
        surroundings.mHasChanged = volumesChanged || state.mWeather.HasChanged();

        // Fog volumes and clouds are the specialized path tracer's volume feature
        // ( kPathFeatureVolumes ). Clouds are traced through their own density, so a change
        // there restarts accumulation as a volume change does.
        if ( state.mKey.mCloudVolumes ) {
            surroundings.mVolumeCount += state.mCloudsModule.GetCloudCount();
            surroundings.mHasChanged |= state.mCloudsModule.HasDensityChanged();
        }

        state.mPathTracing->Prepare( frame, state.mTemporal, surroundings );
        state.mDenoiserModule.Prepare( frame, state.mTemporal, *state.GetRays() );
    }

    // Armature-only hides the procedural draws and restores each one's state after;
    // simulations, background, grid, lights and UI keep running.
    static auto HideSurfaces( WorldViewState &state, const ViewFrame &frame ) -> void {
        auto &graph{ *state.mFrameGraph };

        const auto hide{ [&]( const core::cstr name ) {
            if ( !graph.IsPassPresent( name ) ) {
                return;
            }

            if ( !frame.mShowsMeshes ) {
                if ( !state.mArmatureMeshesHidden ) {
                    state.mArmatureHiddenPasses[name] = graph.FindPass( name )->mIsAlive;
                }

                graph.DisablePass( name );
            }
            else if ( state.mArmatureMeshesHidden && state.mArmatureHiddenPasses[name] ) {
                graph.EnablePass( name );
            }
        } };

        for ( const auto name: kSurfacePasses ) {
            hide( name );
        }

        for ( const auto &feature: state.mFeatures ) {
            for ( const auto name: feature->GetSurfacePasses() ) {
                hide( name );
            }
        }

        state.mArmatureMeshesHidden = !frame.mShowsMeshes;
    }

    // Interfaces, outlines and the editor's tools.
    static auto PrepareOverlays( WorldViewState &state, const ViewFrame &frame ) -> void {
        auto &graph{ *state.mFrameGraph };
        const auto &settings{ frame.mSettings };
        const auto &view{ settings.mView };

        state.mTextRendering.Prepare( frame, state.mTemporal );
        state.mGuiModule.Prepare( frame );
        state.mGameUiModule.Prepare( frame.mInputs.mUiTarget, frame.mWorld, frame.mCamera );
        state.mMousePickingModule.Prepare( frame );
        state.mDebugPasses.Prepare( frame );
        state.mDebugOverlayModule.Prepare( frame );

        // Outlines: the scene's own in every view, the selection where the editor names one.
        state.mSceneOutlines.Prepare( frame );
        state.mSceneOutlines.GetSet().SetComponents( frame.mWorld );
        state.mSelectionOutline.Prepare( frame );
        state.mSelectionOutline.GetSet().SetSelection( frame.mWorld, view.mSelection,
            { .mColor = settings.mSelectionOutlineColor, .mWidth = settings.mSelectionOutlineWidth, .mFade = settings.mSelectionOutlineFade } );

        // The wireframe pass serves both the overlay and the wireframe output.
        SetPassEnabled( graph, kWireframePass, frame.mFinalImage == FinalImageType::eWireframe || view.mWireframeOverlay );
        SetPassEnabled( graph, kInfiniteGridPass, view.mInfiniteGrid );
        HideSurfaces( state, frame );
    }

    auto PrepareForwardPipeline( WorldViewState &state, const ViewFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        state.mWorldState = frame.mWorld ? frame.mWorld->GetRenderState() : core::Ref<WorldRenderState>{};

        PrepareCamera( state, frame );
        PrepareScene( state, frame );
        PrepareOverlays( state, frame );
        PrepareWorldGraph( state, frame );

        state.mWeather.Prepare( frame );
        const bool volumesChanged{ state.mVolumeModule.Prepare( frame ) };
        state.mUserShaders.Prepare( frame );

        if ( state.mKey.mPathTracing ) {
            PreparePathTracing( state, frame, volumesChanged );
        }
        else {
            PrepareRasterLight( state, frame, volumesChanged );
        }

        // Last, because the graph asks by them which passes have work.
        state.mPostEffectsPasses.Prepare( frame, state.mFrameGraph->GetBlackboard() );
        state.mOverlayModule.Prepare( frame, *state.mFrameGraph );
    }
}// namespace mikoto::graphics
