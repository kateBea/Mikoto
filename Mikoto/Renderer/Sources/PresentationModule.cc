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

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>

#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/DebugModule.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Denoising/Denoiser.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/DecalModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/DisplayEffectsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/TemporalModule.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    // Mirrored by the mode constants in ClusterHeatmap_Frag.slang.
    enum class ClusterVisualizationMode : core::u32 {
        eHeatmap,
        eOverlay,
        eGrid,
    };

    // Which cluster lists the heatmap counts. Mirrored by ClusterHeatmap_Frag.slang.
    enum class ClusterHeatmapSource : core::u32 {
        eLights,
        eDecals,
        eLightContribution,// per pixel, only the lights that reach the surface
    };

    // SceneRadianceExport_Comp's group size ( kImageGroupWidth and kImageGroupHeight ).
    static constexpr core::u32 kRadianceExportGroupSize{ 8 };
    static constexpr auto kRadianceCopyPass{ "SceneRadiance_Copy" };
    static constexpr auto kRadianceTransitionPass{ "SceneRadiance_Transition" };

    // How a radiance target arrives and leaves: sampled by any stage ( ReflectionProbeWorld's faces ).
    static constexpr ResourceUsage kRadianceSampledUsage{
        .mStages = PipelineStageFlagsBits::AllCommands,
        .mAccess = BarrierAccessFlagsBits::ShaderSampledRead,
        .mLayout = TextureLayoutBits::ShaderResource,
    };

    PresentationModule::PresentationModule( renderer::rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto PresentationModule::GetFinalImage( FrameGraph& graph ) -> renderer::rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        return graph.GetTexture( mFinalImageHandle );
    }

    auto PresentationModule::SetFinalImageTarget( FinalImageType type ) -> void {
        MKT_BEGIN_PROFILER();
        mPresentTarget = type;
    }

    auto PresentationModule::RegisterTransition( FrameGraph& graph, bool rayTracingConsumers ) -> void {
        MKT_BEGIN_PROFILER();

        // Export a sampled-ready image for ImGui or another view's material.
        // Presentation copies restore this layout, keeping graph history valid.
        const auto& presentData{ graph.GetData<PresentationPassData>() };

        // A general task: it records nothing, it only declares every consumer's stage.
        auto task{ FGTask::General( "ResourceTransition", kPassGroup ) };

        task.Reads( FGPipelineStage::ePixelShader, presentData.mColorImage )
            .Reads( FGPipelineStage::eComputeShader, presentData.mColorImage );

        if ( rayTracingConsumers ) {
            task.Reads( FGPipelineStage::eRayTracingShader, presentData.mColorImage );
        }

        graph.AddTask( task.Executes( []( GeneralContext&, core::Blackboard& ) {
        } ) );
    }

    auto PresentationModule::RegisterRadianceExport( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();

        const auto dimensions{ GetRenderDimensions( mResolution ) };
        const auto radiance{ graph.Create( FGTextureDescription{}
            .SetName( "SceneRadiance_Export" )
            .SetWidth( dimensions.x )
            .SetHeight( dimensions.y )
            .SetDimensions( TextureDimension::eTexture2D )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess )
            .SetFormat( Format::eRGBA16_FLOAT ) ) };
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "SceneRadiance_Export" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "SceneRadianceExport_Comp.slang", FGStageType::eCompute ) ) };

        const auto source{ graph.GetData<PostProcessModuleInfo>().mBeforeToneMapping.mColorImage };

        graph.AddTask( FGTask::Compute( "SceneRadiance_Export", kPassGroup )
            .Reads( source )
            .Writes( radiance )
            .Executes( [source, radiance, pipeline, dimensions]( ComputeContext& ctx, core::Blackboard& ) {
                // Matches SceneRadianceExport_Comp's parameters.
                struct ExportParams {
                    core::u32 mSource{};
                    core::u32 mDestination{};
                    core::u32 mWidth{};
                    core::u32 mHeight{};
                } params{
                    .mSource = ctx.GetSRV( source ),
                    .mDestination = ctx.GetUAV( radiance ),
                    .mWidth = dimensions.x,
                    .mHeight = dimensions.y,
                };

                ctx.SetParameters( params );
                ctx.Bind( pipeline );
                ctx.Dispatch( ( dimensions.x + kRadianceExportGroupSize - 1 ) / kRadianceExportGroupSize,
                    ( dimensions.y + kRadianceExportGroupSize - 1 ) / kRadianceExportGroupSize, 1 );
            } ) );

        // A copy for whoever keeps this frame's image beyond the next render ( each reflection probe
        // face its own texture, so one view can capture several faces in a frame ).
        graph.AddTask( FGTask::Transfer( kRadianceCopyPass, kPassGroup )
            .CopySource( radiance )
            .KeepAlive()
            .Executes( [this, radiance, dimensions]( TransferContext& ctx, core::Blackboard& ) {
                if ( !mRadianceTarget ) {
                    return;
                }

                const rhi::TextureSlice slice{ .mWidth = dimensions.x, .mHeight = dimensions.y };
                ctx.CopyTexture( radiance, slice, mRadianceTargetHandle, slice );
            } ) );

        graph.SetFrameResourceSetup( kRadianceCopyPass, [this]( FGNodeBuilder& builder, core::Blackboard& ) {
            mRadianceTargetHandle = {};

            if ( mRadianceTarget ) {
                mRadianceTargetHandle = builder.ImportTexture( mRadianceTarget, mRadianceTargetInitialized ? kRadianceSampledUsage : ResourceUsage{} );
                builder.UseResource( mRadianceTargetHandle, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            }
        } );

        // Left sampled-ready for the world graph, which reads it into the probe's cube.
        graph.AddTask( FGTask::General( kRadianceTransitionPass, kPassGroup )
            .Reads( FGPipelineStage::ePixelShader, radiance )
            .Reads( FGPipelineStage::eComputeShader, radiance )
            .KeepAlive()
            .Executes( []( GeneralContext&, core::Blackboard& ) {
            } ) );

        graph.SetFrameResourceSetup( kRadianceTransitionPass, [this]( FGNodeBuilder& builder, core::Blackboard& ) {
            if ( mRadianceTarget ) {
                // The same import as the copy's ( imports are deduplicated per graph ).
                const auto target{ builder.ImportTexture( mRadianceTarget ) };
                builder.UseResource( target, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( target, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
            }
        } );

        mFinalImageHandle = radiance;
    }

    auto PresentationModule::SetRadianceTarget( rhi::TextureHandle target, bool initialized ) -> void {
        mRadianceTarget = eastl::move( target );
        mRadianceTargetInitialized = initialized;
    }

    auto PresentationModule::GetTargetImage( const core::Blackboard& b ) -> FGTextureHandle {
        MKT_BEGIN_PROFILER();

        switch ( mPresentTarget ) {
            case FinalImageType::ePostProcessBeforeToneMapping:
                return b.Get<PostProcessModuleInfo>().mBeforeToneMapping.mColorImage;
            case FinalImageType::ePostProcessAfterToneMapping:
                return b.Get<PostProcessModuleInfo>().mAfterToneMapping.mColorImage;
            case FinalImageType::eSsao: {
                const auto &post{ b.Get<PostProcessModuleInfo>() };
                return post.mScreenSpaceAoTarget.mHandle ? post.mScreenSpaceAoTarget : post.mAfterToneMapping.mColorImage;
            }
            case FinalImageType::eRayTracedAmbientOcclusion:
                return b.Get<RayTracingInfo>().mAmbientOcclusion;
            case FinalImageType::eDenoiserColor:
            case FinalImageType::eDenoiserDiffuseAlbedo:
            case FinalImageType::eDenoiserSpecularAlbedo:
            case FinalImageType::eDenoiserNormalRoughness:
            case FinalImageType::eDenoiserDepth:
            case FinalImageType::eDenoiserMotion:
            case FinalImageType::eDenoiserRoughness:
                if ( b.Contains<RayTracingInfo>() ) {
                    const auto &rays{ b.Get<RayTracingInfo>() };
                    if ( rays.mTraceOutputsReady && rays.mSignals.mColor.mHandle ) {
                        if ( mPresentTarget == FinalImageType::eDenoiserColor ) {
                            return rays.mSignals.mColor;
                        }
                        if ( mPresentTarget == FinalImageType::eDenoiserRoughness ) {
                            return rays.mGuides.mNormalRoughness;
                        }
                        return rays.mGuides.GetTextures()[core::as<core::u32>( mPresentTarget ) - core::as<core::u32>( FinalImageType::eDenoiserDiffuseAlbedo )];
                    }
                }
                return b.Get<PostProcessModuleInfo>().mAfterToneMapping.mColorImage;
            case FinalImageType::eDenoiserValidation:
                if ( b.Contains<DenoiserModuleInfo>() ) {
                    const auto &denoiser{ b.Get<DenoiserModuleInfo>() };
                    if ( denoiser.mValidationReady ) {
                        return denoiser.mValidation;
                    }
                }
                return b.Get<PostProcessModuleInfo>().mAfterToneMapping.mColorImage;
            case FinalImageType::eGBuffer_Color:
                return b.Get<PrepassModuleInfo>().mGBufferColorTarget;
            case FinalImageType::eGBuffer_Position:
                return b.Get<PrepassModuleInfo>().mGBufferDistanceTarget;
            case FinalImageType::eGBuffer_Normals:
                return b.Get<PrepassModuleInfo>().mGBufferNormalTarget;
            case FinalImageType::eGBuffer_Emissive:
                return b.Get<PrepassModuleInfo>().mGBufferEmissiveTarget;
            case FinalImageType::eWireframe:
                return b.Get<WireframeData>().mColorImage;
            case FinalImageType::eMeshlets:
            case FinalImageType::eMeshletsIndexed:
            case FinalImageType::eLevelsOfDetail: {
                const auto image{ b.Get<MeshletDebugViewData>().mColorImage };
                return image.mHandle ? image : b.Get<PostProcessModuleInfo>().mAfterToneMapping.mColorImage;
            }
            case FinalImageType::eOverdraw:
                return b.Get<OverdrawDebugViewData>().mColorImage;
            case FinalImageType::eDepthPrepass:
                return b.Get<PrepassModuleInfo>().mDepthPrepassColorTarget;
            case FinalImageType::ePBRadiance_Output:
                return b.Get<GeomShadingModuleInfo>().mColorImage;
            case FinalImageType::ePostProcessVolumes:
            case FinalImageType::eReflectionProbes:
            case FinalImageType::eReflectionProbeCoverage:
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
            case FinalImageType::eDepthOfField:
            case FinalImageType::eTonemap_Output:
                return b.Get<PostProcessModuleInfo>().mAfterToneMapping.mColorImage;

            // Before vignette and display materials, which would change the greys.
            case FinalImageType::eLuminance:
            case FinalImageType::eLightness:
            case FinalImageType::eLightnessDifference:
            case FinalImageType::eExposureColors:

            case FinalImageType::eClusterHeatmap:
            case FinalImageType::eClusterHeatmapOverlay:
            case FinalImageType::eClusterGrid:
            case FinalImageType::eDecalClusterHeatmap:
            case FinalImageType::eDecalClusterHeatmapOverlay:
            case FinalImageType::eLightContribution:
            case FinalImageType::eLightContributionOverlay:
                return b.Get<GeomShadingModuleInfo>().mTonemapColor;
            default:;
        }

        return { FGResourceManager::kInvalidResourceHandle };
    }

    auto PresentationModule::RegisterFullQuadRender( FrameGraph& graph, FGTextureHandle source ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // Create the resources
        auto& info{ graph.GetOrCreate<PresentationPassData>() };

        const auto dimensions{ InferDimensions( mResolution ) };

        auto colorImage{ FGTextureDescription{}
            .SetName( "PresentationPassData_ColorImage01" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( renderer::rhi::Format::eBGRA8_UNORM ) };
        info.mColorImage = graph.Create( colorImage );
        mFinalImageHandle = info.mColorImage;

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "ResourceTransition_Pipeline01" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleStrip )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( renderer::rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "FullQuad_Frag.slang", FGStageType::ePixel ) };
        info.mPipeline = graph.Create( pipelineBuilder );

        info.mClusterHeatmapPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "ClusterHeatmap_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( renderer::rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "ClusterHeatmap_Frag.slang", FGStageType::ePixel ) );

        const auto ssaoDebugPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "SSAODebug_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "SSAODebug_Frag.slang", FGStageType::ePixel ) ) };

        const auto visibilityDebugPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "VisibilityBufferDebug_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "VisibilityBufferDebug_Frag.slang", FGStageType::ePixel ) ) };

        const auto streamingDebugPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "TextureStreamingDebug_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "TextureStreamingDebug_Frag.slang", FGStageType::ePixel ) ) };

        const auto indirectDebugPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "IndirectLightDebug_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "IndirectLightDebug_Frag.slang", FGStageType::ePixel ) ) };

        const auto motionDebugPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "MotionDebug_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "MotionDebug_Frag.slang", FGStageType::ePixel ) ) };

        const auto shadowPagesPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "ShadowPagesDebug_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "ShadowPagesDebug_Frag.slang", FGStageType::ePixel ) ) };

        const auto shadowMapsPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "ShadowMapsDebug_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "ShadowMapsDebug_Frag.slang", FGStageType::ePixel ) ) };

        const auto shadingRatePipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "ShadingRateDebug_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "ShadingRateDebug_Frag.slang", FGStageType::ePixel ) ) };

        const auto guideDebugPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "SurfaceGuideDebug_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "SurfaceGuideDebug_Frag.slang", FGStageType::ePixel ) ) };

        FGPipelineHandle denoiserGuidePipeline{};
        if ( const auto *rays{ graph.GetBlackboard().TryGet<RayTracingInfo>() };
             rays && rays->mSignals.mColor.mHandle ) {
            denoiserGuidePipeline = graph.Create( FGPipelineDescription{}
                .SetName( "DenoiserGuides_Pipeline" )
                .SetPipelineType( rhi::PipelineType::eGraphics )
                .SetTopology( rhi::PrimitiveTopology::eTriangleList )
                .SetCullMode( rhi::CullMode::eNone )
                .SetDepthTest( false )
                .SetDepthWrite( false )
                .SetBlendEnable( false )
                .AddColorFormat( rhi::Format::eBGRA8_UNORM )
                .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
                .PushShader( "DenoiserGuides_Frag.slang", FGStageType::ePixel ) );
        }

        const auto &presentData{ graph.GetData<PresentationPassData>() };
        const auto *rays{ graph.TryGetData<RayTracingInfo>() };

        auto task{ FGTask::Raster( "FinalImage_Resolve", kPassGroup ) };

        // NRD alone provides a validation attachment. Declare its read
        // when allocated; readiness is updated later during filtering.
        if ( const auto *denoiser{ graph.TryGetData<DenoiserModuleInfo>() };
             denoiser && denoiser->mValidation.mHandle != FGResourceManager::kInvalidResourceHandle ) {
            task.Reads( denoiser->mValidation );
        }

        if ( rays ) {
            if ( rays->mSignals.mColor.mHandle ) {
                task.Reads( rays->mSignals.mColor );

                for ( const auto texture: rays->mGuides.GetTextures() ) {
                    task.Reads( texture );
                }
            }
        }

        if ( source.mHandle != FGResourceManager::kInvalidResourceHandle ) {
            task.Reads( source );

            if ( rays ) {
                task.Reads( rays->mAmbientOcclusion );
            }
        }
        else {
            // Declare all selectable sources up front. Output selection
            // can then change without rebuilding the graph, while each
            // source still receives the required read synchronization.
            const auto &prePassData{ graph.GetData<PrepassModuleInfo>() };
            const auto &shadingPassData{ graph.GetData<GeomShadingModuleInfo>() };
            const auto &displayEffectsData{ graph.GetData<DisplayEffectsModuleInfo>() };
            const auto &postProcessData{ graph.GetData<PostProcessModuleInfo>() };

            const FGTextureHandle sources[]{
                prePassData.mGBufferDistanceTarget,
                prePassData.mGBufferNormalTarget,
                prePassData.mGBufferColorTarget,
                prePassData.mGBufferEmissiveTarget,

                displayEffectsData.mVignetteCompositeTarget,
                postProcessData.mScreenSpaceAoTarget,

                graph.GetData<WireframeData>().mColorImage,
                graph.GetData<OverdrawDebugViewData>().mColorImage,
                graph.GetData<MeshletDebugViewData>().mColorImage,

                shadingPassData.mTonemapColor,
                shadingPassData.mColorImage,
                shadingPassData.mShadingRates,

                postProcessData.mBeforeToneMapping.mColorImage,
                postProcessData.mAfterToneMapping.mColorImage,

                prePassData.mDepthPrepassColorTarget,
                rays ? rays->mAmbientOcclusion : FGTextureHandle{},
                prePassData.mPrepassDepthTarget,
                prePassData.mVisibilityTarget,
            };

            for ( const auto handle: sources ) {
                if ( handle.mHandle != FGResourceManager::kInvalidResourceHandle ) {
                    task.Reads( handle );
                }
            }

            // Ray-traced sun shadows need its frame, but no motion.
            if ( const auto *temporal{ graph.TryGetData<TemporalModuleInfo>() }; temporal && temporal->mMotion.mHandle ) {
                task.Reads( temporal->mMotion );
            }

            if ( const auto *shadows{ graph.TryGetData<ShadowMapInfo>() } ) {
                ReadShadowMaps( task, *shadows );
            }

            UseGeometryScene( task, graph.GetData<GeometrySceneInfo>(), FGPipelineStage::ePixelShader );

            // Debug presentation reads the culling result on the GPU. Declare
            // its compute-to-fragment dependency even though the heatmap
            // pipeline is selected only when that output is requested.
            task.Reads( graph.GetData<CameraModuleInfo>().mCameraData );
            ReadLights( task, graph );
            ReadAmbientLight( task, graph );

            if ( rays && rays->mRadianceCache.mFrame.mHandle ) {
                // The lookup reads through writable views.
                task.Reads( rays->mRadianceCache.mFrame )
                    .ReadsStorage( FGPipelineStage::ePixelShader, rays->mRadianceCache.mKeys )
                    .ReadsStorage( FGPipelineStage::ePixelShader, rays->mRadianceCache.mEntries );
            }

            // The decal heatmap reads the decals' cluster lists the same way.
            ReadDecals( task, graph );
        }

        task.ColorAttachment( presentData.mColorImage );

        graph.AddTask( task.Executes( [this, source, ssaoDebugPipeline, visibilityDebugPipeline, streamingDebugPipeline, guideDebugPipeline, motionDebugPipeline, shadowPagesPipeline, shadowMapsPipeline, shadingRatePipeline, indirectDebugPipeline, denoiserGuidePipeline]( RasterContext& ctx, core::Blackboard& b ) {
            const auto& presentData{ b.Get<PresentationPassData>() };
            const auto& geometryData{ b.Get<GeometrySceneInfo>() };

            const bool fixedSource{ source.mHandle != FGResourceManager::kInvalidResourceHandle };
            const bool decalHeatmap{ mPresentTarget == FinalImageType::eDecalClusterHeatmap || mPresentTarget == FinalImageType::eDecalClusterHeatmapOverlay };
            const bool contribution{ mPresentTarget == FinalImageType::eLightContribution || mPresentTarget == FinalImageType::eLightContributionOverlay };
            const bool heatmapOverlay{ mPresentTarget == FinalImageType::eClusterHeatmapOverlay || mPresentTarget == FinalImageType::eDecalClusterHeatmapOverlay ||
                mPresentTarget == FinalImageType::eLightContributionOverlay };
            const bool heatmap{ !fixedSource && ( mPresentTarget == FinalImageType::eClusterHeatmap || mPresentTarget == FinalImageType::eClusterHeatmapOverlay ||
                mPresentTarget == FinalImageType::eClusterGrid || decalHeatmap || contribution ) };
            const bool rayAoDebug{ mPresentTarget == FinalImageType::eRayTracedAmbientOcclusion };
            const bool denoiserDebug{ mPresentTarget == FinalImageType::eDenoiserValidation };
            const bool guideTarget{ mPresentTarget >= FinalImageType::eDenoiserColor && mPresentTarget <= FinalImageType::eDenoiserRoughness };
            const bool denoiserGuideDebug{ guideTarget && b.Contains<RayTracingInfo>() && b.Get<RayTracingInfo>().mTraceOutputsReady && b.Get<RayTracingInfo>().mSignals.mColor.mHandle };
            const bool ssaoDebug{ rayAoDebug || ( !fixedSource && mPresentTarget == FinalImageType::eSsao &&
                b.Get<PostProcessModuleInfo>().mScreenSpaceAoTarget.mHandle ) };
            const bool virtualView{ mPresentTarget >= FinalImageType::eVirtualClusters && mPresentTarget <= FinalImageType::eTriangleSize };

            // Without a visibility buffer the finished image shows instead.
            const bool visibilityDebug{ !fixedSource && ( mPresentTarget == FinalImageType::eVisibilityBuffer || virtualView ) &&
                b.Get<PrepassModuleInfo>().mVisibilityBufferEnabled };

            const bool streamingDebug{ !fixedSource && mPresentTarget == FinalImageType::eTextureStreaming &&
                b.Get<PrepassModuleInfo>().mVisibilityBufferEnabled };

            const auto* temporal{ b.TryGet<TemporalModuleInfo>() };
            const bool motionDebug{ !fixedSource && mPresentTarget == FinalImageType::eMotion && temporal && temporal->mMotion.mHandle };

            // One without a sun wasn't filled this frame.
            const auto* shadows{ b.TryGet<ShadowMapInfo>() };
            const bool shadowPagesDebug{ !fixedSource && mPresentTarget == FinalImageType::eShadowPages && shadows && shadows->mHasPages };

            const bool shadowMapsDebug{ !fixedSource && mPresentTarget >= FinalImageType::eShadowTexels && mPresentTarget <= FinalImageType::eShadowTiles &&
                shadows && shadows->mRecordCount != 0 };

            const auto rates{ b.Contains<GeomShadingModuleInfo>() ? b.Get<GeomShadingModuleInfo>().mShadingRates : FGTextureHandle{} };
            const bool rateDebug{ !fixedSource && mPresentTarget == FinalImageType::eShadingRate && rates.mHandle };

            const bool guideDebug{ !fixedSource && ( mPresentTarget == FinalImageType::eGBuffer_Position || mPresentTarget == FinalImageType::eGBuffer_Normals ) };

            const bool indirectDebug{ !fixedSource && mPresentTarget >= FinalImageType::eAmbientLight && mPresentTarget <= FinalImageType::eRadianceCacheState };

            if ( indirectDebug ) {
                const auto& prepass{ b.Get<PrepassModuleInfo>() };
                const auto* tracing{ b.TryGet<RayTracingInfo>() };
                struct Parameters {
                    SPointer mCamera{};
                    core::u64 mRadianceCache{};
                    core::u32 mDistances{};
                    core::u32 mNormals{};
                    core::u32 mMode{};
                } parameters{
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mRadianceCache = tracing && tracing->mRadianceCache.mFrame.mHandle ? ctx.GetAddress( tracing->mRadianceCache.mFrame ) : 0,
                    .mDistances = ctx.GetSRV( prepass.mGBufferDistanceTarget ),
                    .mNormals = ctx.GetSRV( prepass.mGBufferNormalTarget ),
                    .mMode = static_cast<core::u32>( mPresentTarget ) - static_cast<core::u32>( FinalImageType::eAmbientLight ),
                };
                ctx.SetParameters( parameters );
            }
            else if ( denoiserGuideDebug ) {
                struct Parameters {
                    core::u32 mTexture{};
                    core::u32 mSampler{};
                    core::u32 mMode{};
                } parameters{
                    .mTexture = ctx.GetSRV( GetTargetImage( b ) ),
                    .mSampler = ctx.GetSampler( geometryData.mBasicSampler ),
                    .mMode = static_cast<core::u32>( mPresentTarget ) - static_cast<core::u32>( FinalImageType::eDenoiserColor ),
                };
                ctx.SetParameters( parameters );
            }
            else if ( heatmap ) {
                const auto& prepass{ b.Get<PrepassModuleInfo>() };
                const auto* decals{ b.TryGet<DecalModuleInfo>() };
                struct HeatmapParams {
                    SPointer mCamera{};
                    core::u32 mSceneTexture{};
                    core::u32 mDepthTexture{};
                    core::u32 mSampler{};
                    core::u32 mMode{};
                    core::f32 mOpacity{ 0.55f };
                    core::u32 mSource{};// ClusterHeatmapSource
                    core::u64 mDecals{};// the DecalFrame: count its cluster lists instead of the lights'
                } params{
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mSceneTexture = ctx.GetSRV( GetTargetImage( b ) ),
                    .mDepthTexture = ctx.GetSRV( prepass.mPrepassDepthTarget ),
                    .mSampler = ctx.GetSampler( geometryData.mBasicSampler ),
                    .mMode = static_cast<core::u32>( mPresentTarget == FinalImageType::eClusterGrid ? ClusterVisualizationMode::eGrid :
                        heatmapOverlay ? ClusterVisualizationMode::eOverlay : ClusterVisualizationMode::eHeatmap ),
                    .mSource = static_cast<core::u32>( decalHeatmap ? ClusterHeatmapSource::eDecals :
                        contribution ? ClusterHeatmapSource::eLightContribution : ClusterHeatmapSource::eLights ),
                    .mDecals = decalHeatmap && decals ? ctx.GetAddress( decals->mFrame ) : 0,
                };
                ctx.SetParameters( params );
            }
            else if ( guideDebug ) {
                struct Parameters {
                    SPointer mCamera{};
                    core::u32 mGuide{};
                    core::u32 mShowsNormal{};
                } parameters{
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mGuide = ctx.GetSRV( GetTargetImage( b ) ),
                    .mShowsNormal = mPresentTarget == FinalImageType::eGBuffer_Normals ? 1u : 0u,
                };
                ctx.SetParameters( parameters );
            }
            else if ( motionDebug ) {
                struct Parameters {
                    core::u32 mMotion{};
                } parameters{
                    .mMotion = ctx.GetSRV( temporal->mMotion ),
                };
                ctx.SetParameters( parameters );
            }
            else if ( shadowPagesDebug ) {
                struct Parameters {
                    SPointer mFrame{};
                    SPointer mCamera{};
                    core::u32 mDepth{};
                } parameters{
                    .mFrame = ctx.GetAddress( shadows->mPages.mFrame ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                };
                ctx.SetParameters( parameters );
            }
            else if ( rateDebug ) {
                // Matches Parameters in ShadingRateDebug_Frag.slang.
                struct Parameters {
                    core::u32 mRates{};
                    core::u32 mWidth{};
                    core::u32 mHeight{};
                };
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                ctx.SetParameters( Parameters{
                    .mRates = ctx.GetSRV( rates ),
                    .mWidth = static_cast<core::u32>( width ),
                    .mHeight = static_cast<core::u32>( height ),
                } );
            }
            else if ( shadowMapsDebug ) {
                // Matches Parameters in ShadowMapsDebug_Frag.slang.
                struct Parameters {
                    SPointer mCamera{};
                    SPointer mRecords{};
                    core::u32 mRecordCount{};
                    core::u32 mDepth{};
                    core::u32 mAtlas{};
                    core::u32 mMode{};
                } parameters{
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mRecords = ctx.GetAddress( shadows->mRecordsBuffer ),
                    .mRecordCount = shadows->mRecordCount,
                    .mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                    .mAtlas = ctx.GetSRV( shadows->mAtlas ),
                    .mMode = static_cast<core::u32>( mPresentTarget ) - static_cast<core::u32>( FinalImageType::eShadowTexels ),
                };
                ctx.SetParameters( parameters );
            }
            else if ( streamingDebug ) {
                const auto& prepass{ b.Get<PrepassModuleInfo>() };
                struct Parameters {
                    SPointer mScene{};
                    SPointer mMaterials{};
                    core::u32 mVisibility{};
                    core::u32 mDepth{};
                } parameters{
                    .mScene = ctx.GetAddress( geometryData.mSceneBuffer ),
                    .mMaterials = ctx.GetAddress( geometryData.mMaterialBuffer ),
                    .mVisibility = ctx.GetSRV( prepass.mVisibilityTarget ),
                    .mDepth = ctx.GetSRV( prepass.mPrepassDepthTarget ),
                };
                ctx.SetParameters( parameters );
            }
            else if ( visibilityDebug ) {
                const auto& prepass{ b.Get<PrepassModuleInfo>() };
                struct Parameters {
                    SPointer mScene{};
                    SPointer mCamera{};
                    core::u32 mVisibility{};
                    core::u32 mDepth{};
                    core::u32 mView{};
                } parameters{
                    .mScene = ctx.GetAddress( geometryData.mSceneBuffer ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mVisibility = ctx.GetSRV( prepass.mVisibilityTarget ),
                    .mDepth = ctx.GetSRV( prepass.mPrepassDepthTarget ),
                    // Zero shows the objects, then the views in their order.
                    .mView = virtualView ? static_cast<core::u32>( mPresentTarget ) - static_cast<core::u32>( FinalImageType::eVirtualClusters ) + 1 : 0,
                };
                ctx.SetParameters( parameters );
            }
            else {
                struct DrawParams {
                    core::u32 mTextureIndex{};
                    core::u32 mSamplerIndex{};
                } params{
                    .mTextureIndex = ctx.GetSRV( fixedSource && !rayAoDebug && !denoiserDebug && !guideTarget ? source : GetTargetImage( b ) ),
                    .mSamplerIndex = ctx.GetSampler( geometryData.mBasicSampler )
                };
                ctx.SetParameters( params );
            }

            const auto dimensions{ InferDimensions( mResolution ) };

            const auto graphicsState{ RenderBeginDescription{}
                .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                .AddRenderTarget( presentData.mColorImage, renderer::rhi::Color{ .0f }, renderer::rhi::LoadOp::eClear ) };
            ctx.BeginRender( graphicsState );

            ctx.SetViewport( renderer::rhi::ViewportState{}
                .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

            // Debug views select their own fragment shaders within the existing presentation draw.
            auto pipeline{ presentData.mPipeline };

            if ( indirectDebug ) {
                pipeline = indirectDebugPipeline;
            }
            else if ( denoiserGuideDebug ) {
                pipeline = denoiserGuidePipeline;
            }
            else if ( heatmap ) {
                pipeline = presentData.mClusterHeatmapPipeline;
            }
            else if ( ssaoDebug ) {
                pipeline = ssaoDebugPipeline;
            }
            else if ( visibilityDebug ) {
                pipeline = visibilityDebugPipeline;
            }
            else if ( streamingDebug ) {
                pipeline = streamingDebugPipeline;
            }
            else if ( motionDebug ) {
                pipeline = motionDebugPipeline;
            }
            else if ( shadowPagesDebug ) {
                pipeline = shadowPagesPipeline;
            }
            else if ( shadowMapsDebug ) {
                pipeline = shadowMapsPipeline;
            }
            else if ( rateDebug ) {
                pipeline = shadingRatePipeline;
            }
            else if ( guideDebug ) {
                pipeline = guideDebugPipeline;
            }

            ctx.Bind( pipeline );
            ctx.Draw( 3 );

            ctx.EndRender();
        } ) );


    }
}// namespace mikoto::renderer
