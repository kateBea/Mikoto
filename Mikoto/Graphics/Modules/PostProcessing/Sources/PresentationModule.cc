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

#include <EASTL/fixed_vector.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/Lighting/IndirectLightingModule.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/Overlays/DebugModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/DepthOfFieldModule.hh>
#include <Graphics/Modules/PostProcessing/PostProcessModule.hh>
#include <Graphics/Modules/PostProcessing/PresentationModule.hh>
#include <Graphics/Modules/PostProcessing/TemporalModule.hh>
#include <Graphics/Modules/RayTracing/Denoiser.hh>
#include <Graphics/Modules/RayTracing/RayTracingModule.hh>
#include <Graphics/Modules/Surfaces/DecalModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Math/Math.hh>

#include <Memory/MemoryProfiler.hh>

#include <Rhi/Utility.hh>

#include <Scene/Component.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace mikoto::rhi;

    // =================================================
    // Effects of the display
    // =================================================

    DisplayEffectsModule::DisplayEffectsModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto DisplayEffectsModule::Prepare( const ViewFrame &frame ) -> void {
        mScene = frame.mWorld;
        mCamera = frame.mCamera;
    }

    auto DisplayEffectsModule::SetMultisampling( rhi::Multisampling multisampling ) -> void {
    }

    auto DisplayEffectsModule::RegisterVignetteShapeRenderPass( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();
        auto& info{ graph.GetOrCreate<DisplayEffectsModuleInfo>() };

        /*
          * TODO: Everything can be rendered in a single pass. There is no need to generate
          * a separate shape mask beforehand. Instead, the signed distance function (SDF)
          * and smoothstep are evaluated directly in the fragment shader.
          *
          * Example:
          *
          * float4 MainPS(float2 uv : TEXCOORD0) : SV_Target
          * {
          *     float3 sceneColor = sceneTexture.Sample(linearSampler, uv).rgb;
          *
          *     float2 p = (uv - center) * 2.0;
          *     p.x *= aspectRatio;
          *
          *     float distanceToEdge;
          *     if (shape == 0) {
          *         distanceToEdge = length(p) - radius;
          *     } else {
          *         distanceToEdge = SignedDistanceBox(p, halfSize);
          *     }
          *
          *     float mask = smoothstep(-feather, feather, distanceToEdge);
          *     float alpha = saturate(mask * strength);
          *
          *     float3 result = lerp(sceneColor, vignetteColor, alpha);
          *     return float4(result, 1.0);
          * }
          * */

        const auto [width, height]{ InferDimensions( mResolution ) };

        // https://iquilezles.org/articles/distfunctions/
        // https://iquilezles.org/articles/distfunctions2d/
        info.mVignetteShapeTarget = graph.Create( FGTextureDescription{}
            .SetName( "Vignette_ShapeMask" )
            .SetWidth( core::as<core::u32>( width ) )
            .SetHeight( core::as<core::u32>( height ) )
            .SetFormat( rhi::Format::eR16_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );

        info.mVignetteShapePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Vignette_ShapePipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eR16_FLOAT )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "VignetteShape_Frag.slang", FGStageType::ePixel ) );

        graph.AddTask( FGTask::Raster( "Vignette_RenderShape", kPassGroup )
            .ColorAttachment( graph.GetData<DisplayEffectsModuleInfo>().mVignetteShapeTarget )
            .Executes( [this]( RasterContext& ctx, core::Blackboard& blackboard ) {
                auto& effects{ blackboard.Get<DisplayEffectsModuleInfo>() };
                const auto* camera{ dynamic_cast<const scene::SceneCamera*>( mCamera ) };

                if ( !camera ) {
                    return;
                }

                effects.mVignetteEnabled = camera->GetVignetteSettings().mEnabled &&
                                           camera->GetVignetteSettings().mStrength > 0.0f;

                if ( !effects.mVignetteEnabled ) {
                    return;
                }

                const auto& settings{ camera->GetVignetteSettings() };
                const auto [width, height]{ InferDimensions( mResolution ) };
                // Keep offsets identical to VignetteShape_Frag.slang.
                struct DrawParams {
                    core::float2 mCenter{};
                    core::float2 mHalfSize{};
                    core::f32 mAspectRatio{};
                    core::f32 mFeather{};
                    core::u32 mShape{};
                    core::u32 mPadding{};
                } params{
                    .mCenter = settings.mCenter,
                    .mHalfSize = settings.mHalfSize,
                    .mAspectRatio = settings.mAspectCorrect ? width / height : 1.0f,
                    .mFeather = settings.mFeather,
                    .mShape = core::as<core::u32>( settings.mShape )
                };

                ctx.SetParameters( params );

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( effects.mVignetteShapeTarget, rhi::Color{ 0.0f }, rhi::LoadOp::eClear ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( width, height ) ) );
                ctx.Bind( effects.mVignetteShapePipeline );
                ctx.Draw( 3 );
                ctx.EndRender();
            } ) );
    }

    auto DisplayEffectsModule::RegisterVignetteShapeCompositePass( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();

        auto& info{ graph.GetOrCreate<DisplayEffectsModuleInfo>() };
        const auto [width, height]{ InferDimensions( mResolution ) };

        // Second fullscreen draw: display color + shape mask + camera tint/strength -> vignetted color.
        info.mVignetteCompositeTarget = graph.Create( FGTextureDescription{}
            .SetName( "Vignette_CompositeColor" )
            .SetWidth( core::as<core::u32>( width ) )
            .SetHeight( core::as<core::u32>( height ) )
            .SetFormat( rhi::Format::eRGBA8_UNORM )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );

        info.mVignetteCompositePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Vignette_CompositePipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "VignetteComposite_Frag.slang", FGStageType::ePixel ) );

        const auto sampler{ graph.Create( FGSamplerDescription{}
            .SetName( "Vignette_LinearClamp" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) ) };

        const auto& effects{ graph.GetData<DisplayEffectsModuleInfo>() };

        graph.AddTask( FGTask::Raster( "Vignette_Composite", kPassGroup )
            .Reads( effects.mVignetteShapeTarget )
            .Reads( graph.GetData<GeomShadingModuleInfo>().mTonemapColor )
            .ColorAttachment( effects.mVignetteCompositeTarget )
            .Executes( [this, sampler]( RasterContext& ctx, core::Blackboard& blackboard ) {
                auto& effects{ blackboard.Get<DisplayEffectsModuleInfo>() };
                const auto* camera{ dynamic_cast<const scene::SceneCamera*>( mCamera ) };

                // This pass depends on tone mapping, so this frame's depth of field has run.
                effects.mVignetteEnabled = effects.mVignetteEnabled && !blackboard.Get<DepthOfFieldModuleInfo>().mVisualized;

                if ( !effects.mVignetteEnabled || !camera ) {
                    return;
                }

                const auto& settings{ camera->GetVignetteSettings() };

                // Keep offsets identical to VignetteComposite_Frag.slang.
                struct DrawParams {
                    core::u32 mSceneImage{};
                    core::u32 mMaskImage{};
                    core::u32 mSampler{};
                    core::f32 mStrength{};
                    core::float3 mColor{};
                    core::f32 mPadding{};
                } params{
                    .mSceneImage = ctx.GetSRV( blackboard.Get<GeomShadingModuleInfo>().mTonemapColor ),
                    .mMaskImage = ctx.GetSRV( effects.mVignetteShapeTarget ),
                    .mSampler = ctx.GetSampler( sampler ),
                    .mStrength = settings.mStrength,
                    .mColor = settings.mColor
                };

                ctx.SetParameters( params );

                const auto [width, height]{ InferDimensions( mResolution ) };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( effects.mVignetteCompositeTarget, rhi::Color{ 0.0f }, rhi::LoadOp::eClear ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( width, height ) ) );
                ctx.Bind( effects.mVignetteCompositePipeline );
                ctx.Draw( 3 );
                ctx.EndRender();
            } ) );
    }

    // =================================================
    // Helpers
    // =================================================

    auto HelperModule::RegisterImageBlitPass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();
        graph.AddTask( FGTask::Raster( "ImageBlitPass", kPassGroup )
            .Executes( []( RasterContext &ctx, core::Blackboard &b ) {
                // const auto &data{ b.Get<ImageBlitModuleInfo>() };
                // struct ComputeParams {
                //     u32 mInputImageID{};
                //     u32 mOutPutImageID{};
                // } params{
                //     //.mBufferIndex = ctx.GetUAV( data.mComputeBuffer )
                // };
                //
                // ctx.SetParameters( params );
                // ctx.Bind( data.mPipelineHandle );
                //
                // ctx.Dispatch( 1, 1, 1 );
            } ) );
    }

    // =================================================
    // The finished picture
    // =================================================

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

    static constexpr auto kResolvePass{ "FinalImage_Resolve" };
    static constexpr auto kFinalImageFormat{ Format::eBGRA8_UNORM };

    static auto CreateFullQuadPipeline( FrameGraph& graph, const core::cstr name, const core::cstr pixelShader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( kFinalImageFormat )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( pixelShader, FGStageType::ePixel ) );
    }

    // How a radiance target arrives and leaves: sampled by any stage ( ReflectionProbeWorld's faces ).
    static constexpr ResourceUsage kRadianceSampledUsage{
        .mStages = PipelineStageFlagsBits::AllCommands,
        .mAccess = BarrierAccessFlagsBits::ShaderSampledRead,
        .mLayout = TextureLayoutBits::ShaderResource,
    };

    PresentationModule::PresentationModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto PresentationModule::GetFinalImage( FrameGraph& graph ) -> rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        return graph.GetTexture( mFinalImageHandle );
    }

    auto PresentationModule::Prepare( const ViewFrame &frame ) -> void {
        mPresentTarget = frame.mFinalImage;
        mRadianceTarget = frame.mInputs.mRadianceTarget;
        mRadianceTargetInitialized = frame.mInputs.mRadianceTargetInitialized;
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
        const auto pipeline{ graph.CreateCompute( "SceneRadiance_Export", "SceneRadianceExport_Comp.slang" ) };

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
                ctx.DispatchThreads( dimensions, kRadianceExportGroupSize );
            } ) );

        const auto targets{ graph.ImportTextures( "SceneRadiance_Target", [this]() -> eastl::vector<FGFrameTexture> {
            if ( !mRadianceTarget ) {
                return {};
            }

            return { { .mTexture = mRadianceTarget, .mInitialUsage = mRadianceTargetInitialized ? kRadianceSampledUsage : ResourceUsage{} } };
        } ) };

        // A copy for whoever keeps this frame's image beyond the next render ( each reflection probe
        // face its own texture, so one view can capture several faces in a frame ).
        graph.AddTask( FGTask::Transfer( kRadianceCopyPass, kPassGroup )
            .CopySource( radiance )
            .CopyDestination( targets )
            .KeepAlive()
            .Executes( [this, radiance, dimensions]( TransferContext& ctx, core::Blackboard& ) {
                if ( !mRadianceTarget ) {
                    return;
                }

                const rhi::TextureSlice slice{ .mWidth = dimensions.x, .mHeight = dimensions.y };
                ctx.CopyTexture( radiance, slice, ctx.Find( mRadianceTarget ), slice );
            } ) );

        // Left sampled-ready for the world graph, which reads it into the probe's cube.
        graph.AddTask( FGTask::General( kRadianceTransitionPass, kPassGroup )
            .Reads( FGPipelineStage::ePixelShader, radiance )
            .Reads( FGPipelineStage::eComputeShader, radiance )
            .Reads( FGPipelineStage::ePixelShader, targets )
            .Reads( FGPipelineStage::eComputeShader, targets )
            .KeepAlive()
            .Executes( []( GeneralContext&, core::Blackboard& ) {
            } ) );

        mFinalImageHandle = radiance;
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

        return { FGResources::kInvalidResourceHandle };
    }

    auto PresentationModule::RegisterFullQuadRender( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto& info{ graph.GetOrCreate<PresentationPassData>() };
        const auto dimensions{ InferDimensions( mResolution ) };

        info.mColorImage = graph.Create( FGTextureDescription{}
            .SetName( "PresentationPassData_ColorImage01" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetMultisampling( rhi::Multisampling::eMsaaX1 )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( kFinalImageFormat ) );
        mFinalImageHandle = info.mColorImage;

        info.mPipeline = CreateFullQuadPipeline( graph, "FinalImage_Pipeline", "FullQuad_Frag.slang" );

        // Every image that one can look at is an input. For who can't look, the graph drops what only makes those.
        if ( graph.GetFlags().Has( FrameGraphFlagsBits::EnableDebugResources ) ) {
            RegisterChosenImage( graph );
        }
        else {
            RegisterFinishedImage( graph );
        }
    }

    auto PresentationModule::RegisterFinishedImage( FrameGraph& graph ) -> void {
        const auto source{ graph.GetData<PostProcessModuleInfo>().mAfterToneMapping.mColorImage };

        graph.AddTask( FGTask::Raster( kResolvePass, kPassGroup )
            .Reads( source )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .Executes( [this, source]( RasterContext& ctx, core::Blackboard& b ) {
                SetImage( ctx, b, source );
                Draw( ctx, b, b.Get<PresentationPassData>().mPipeline );
            } ) );
    }

    auto PresentationModule::SetImage( RasterContext& ctx, const core::Blackboard& b, const FGTextureHandle image ) const -> void {
        struct Parameters {
            core::u32 mTexture{};
            core::u32 mSampler{};
        } parameters{
            .mTexture = ctx.GetSRV( image ),
            .mSampler = ctx.GetSampler( b.Get<GeometrySceneInfo>().mBasicSampler ),
        };

        ctx.SetParameters( parameters );
    }

    auto PresentationModule::Draw( RasterContext& ctx, const core::Blackboard& b, const FGPipelineHandle pipeline ) const -> void {
        const auto [width, height]{ InferDimensions( mResolution ) };

        ctx.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
            .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, rhi::Color{ .0f }, rhi::LoadOp::eClear ) );

        ctx.SetViewport( rhi::ViewportState{}
            .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( width ), core::as<core::f32>( height ) ) ) );

        ctx.Bind( pipeline );
        ctx.Draw( 3 );
        ctx.EndRender();
    }

    auto PresentationModule::RegisterChosenImage( FrameGraph& graph ) -> void {
        const auto clusterHeatmapPipeline{ CreateFullQuadPipeline( graph, "ClusterHeatmap_Pipeline", "ClusterHeatmap_Frag.slang" ) };
        const auto ssaoDebugPipeline{ CreateFullQuadPipeline( graph, "SSAODebug_Pipeline", "SSAODebug_Frag.slang" ) };
        const auto visibilityDebugPipeline{ CreateFullQuadPipeline( graph, "VisibilityBufferDebug_Pipeline", "VisibilityBufferDebug_Frag.slang" ) };
        const auto streamingDebugPipeline{ CreateFullQuadPipeline( graph, "TextureStreamingDebug_Pipeline", "TextureStreamingDebug_Frag.slang" ) };
        const auto indirectDebugPipeline{ CreateFullQuadPipeline( graph, "IndirectLightDebug_Pipeline", "IndirectLightDebug_Frag.slang" ) };
        const auto motionDebugPipeline{ CreateFullQuadPipeline( graph, "MotionDebug_Pipeline", "MotionDebug_Frag.slang" ) };
        const auto shadowPagesPipeline{ CreateFullQuadPipeline( graph, "ShadowPagesDebug_Pipeline", "ShadowPagesDebug_Frag.slang" ) };
        const auto shadowMapsPipeline{ CreateFullQuadPipeline( graph, "ShadowMapsDebug_Pipeline", "ShadowMapsDebug_Frag.slang" ) };
        const auto shadingRatePipeline{ CreateFullQuadPipeline( graph, "ShadingRateDebug_Pipeline", "ShadingRateDebug_Frag.slang" ) };
        const auto guideDebugPipeline{ CreateFullQuadPipeline( graph, "SurfaceGuideDebug_Pipeline", "SurfaceGuideDebug_Frag.slang" ) };

        FGPipelineHandle denoiserGuidePipeline{};

        if ( const auto *rays{ graph.TryGetData<RayTracingInfo>() }; rays && rays->mSignals.mColor.mHandle ) {
            denoiserGuidePipeline = CreateFullQuadPipeline( graph, "DenoiserGuides_Pipeline", "DenoiserGuides_Frag.slang" );
        }

        const auto &presentData{ graph.GetData<PresentationPassData>() };
        const auto *rays{ graph.TryGetData<RayTracingInfo>() };

        auto task{ FGTask::Raster( kResolvePass, kPassGroup ) };

        // NRD alone provides a validation attachment. Declare its read
        // when allocated; readiness is updated later during filtering.
        if ( const auto *denoiser{ graph.TryGetData<DenoiserModuleInfo>() };
             denoiser && denoiser->mValidation.mHandle != FGResources::kInvalidResourceHandle ) {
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
            if ( handle.mHandle != FGResources::kInvalidResourceHandle ) {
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

        task.ColorAttachment( presentData.mColorImage );

        graph.AddTask( task.Executes( [this, clusterHeatmapPipeline, ssaoDebugPipeline, visibilityDebugPipeline, streamingDebugPipeline, guideDebugPipeline, motionDebugPipeline, shadowPagesPipeline, shadowMapsPipeline, shadingRatePipeline, indirectDebugPipeline, denoiserGuidePipeline]( RasterContext& ctx, core::Blackboard& b ) {
            const auto& presentData{ b.Get<PresentationPassData>() };
            const auto& geometryData{ b.Get<GeometrySceneInfo>() };

            const bool decalHeatmap{ mPresentTarget == FinalImageType::eDecalClusterHeatmap || mPresentTarget == FinalImageType::eDecalClusterHeatmapOverlay };
            const bool contribution{ mPresentTarget == FinalImageType::eLightContribution || mPresentTarget == FinalImageType::eLightContributionOverlay };
            const bool heatmapOverlay{ mPresentTarget == FinalImageType::eClusterHeatmapOverlay || mPresentTarget == FinalImageType::eDecalClusterHeatmapOverlay ||
                mPresentTarget == FinalImageType::eLightContributionOverlay };
            const bool heatmap{ mPresentTarget == FinalImageType::eClusterHeatmap || mPresentTarget == FinalImageType::eClusterHeatmapOverlay ||
                mPresentTarget == FinalImageType::eClusterGrid || decalHeatmap || contribution };
            const bool rayAoDebug{ mPresentTarget == FinalImageType::eRayTracedAmbientOcclusion };
            const bool guideTarget{ mPresentTarget >= FinalImageType::eDenoiserColor && mPresentTarget <= FinalImageType::eDenoiserRoughness };
            const bool denoiserGuideDebug{ guideTarget && b.Contains<RayTracingInfo>() && b.Get<RayTracingInfo>().mTraceOutputsReady && b.Get<RayTracingInfo>().mSignals.mColor.mHandle };
            const bool ssaoDebug{ rayAoDebug || ( mPresentTarget == FinalImageType::eSsao &&
                b.Get<PostProcessModuleInfo>().mScreenSpaceAoTarget.mHandle ) };
            const bool virtualView{ mPresentTarget >= FinalImageType::eVirtualClusters && mPresentTarget <= FinalImageType::eTriangleSize };

            // Without a visibility buffer the finished image shows instead.
            const bool visibilityDebug{ ( mPresentTarget == FinalImageType::eVisibilityBuffer || virtualView ) &&
                b.Get<PrepassModuleInfo>().mVisibilityBufferEnabled };

            const bool streamingDebug{ mPresentTarget == FinalImageType::eTextureStreaming &&
                b.Get<PrepassModuleInfo>().mVisibilityBufferEnabled };

            const auto* temporal{ b.TryGet<TemporalModuleInfo>() };
            const bool motionDebug{ mPresentTarget == FinalImageType::eMotion && temporal && temporal->mMotion.mHandle };

            // One without a sun wasn't filled this frame.
            const auto* shadows{ b.TryGet<ShadowMapInfo>() };
            const bool shadowPagesDebug{ mPresentTarget == FinalImageType::eShadowPages && shadows && shadows->mHasPages };

            const bool shadowMapsDebug{ mPresentTarget >= FinalImageType::eShadowTexels && mPresentTarget <= FinalImageType::eShadowTiles &&
                shadows && shadows->mRecordCount != 0 };

            const auto rates{ b.Contains<GeomShadingModuleInfo>() ? b.Get<GeomShadingModuleInfo>().mShadingRates : FGTextureHandle{} };
            const bool rateDebug{ mPresentTarget == FinalImageType::eShadingRate && rates.mHandle };

            const bool guideDebug{ mPresentTarget == FinalImageType::eGBuffer_Position || mPresentTarget == FinalImageType::eGBuffer_Normals };

            const bool indirectDebug{ mPresentTarget >= FinalImageType::eAmbientLight && mPresentTarget <= FinalImageType::eRadianceCacheState };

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
                SetImage( ctx, b, GetTargetImage( b ) );
            }

            // Debug views select their own fragment shaders within the existing presentation draw.
            auto pipeline{ presentData.mPipeline };

            if ( indirectDebug ) {
                pipeline = indirectDebugPipeline;
            }
            else if ( denoiserGuideDebug ) {
                pipeline = denoiserGuidePipeline;
            }
            else if ( heatmap ) {
                pipeline = clusterHeatmapPipeline;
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

            Draw( ctx, b, pipeline );
        } ) );
    }

}// namespace mikoto::graphics
