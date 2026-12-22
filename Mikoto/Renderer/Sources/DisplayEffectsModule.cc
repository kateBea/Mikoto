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

#include <Memory/MemoryProfiler.hh>

#include <Math/Math.hh>

#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/DepthOfFieldModule.hh>
#include <Renderer/ForwardRenderer/Passes/DisplayEffectsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>

#include <Scene/World.hh>
#include <Scene/Component.hh>
#include <Scene/SceneCamera.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    DisplayEffectsModule::DisplayEffectsModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto DisplayEffectsModule::SetScene( const scene::World* scene ) -> void {
        MKT_BEGIN_PROFILER();
        mScene = scene;
    }

    auto DisplayEffectsModule::SetCamera( const scene::Camera* camera ) -> void {
        MKT_BEGIN_PROFILER();
        mCamera = camera;
    }

    auto DisplayEffectsModule::SetMultisampling( rhi::Multisampling multisampling ) -> void {
    }

    auto DisplayEffectsModule::RegisterLensDirtPass( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        graph.AddTask( FGTask::Raster( "LensDirt" )
            .Executes( []( RasterContext&, core::Blackboard& ) {
                // Nothing
            } ) );
    }

    auto DisplayEffectsModule::RegisterLensFlarePass( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        graph.AddTask( FGTask::Raster( "LensFlare" )
            .Executes( []( RasterContext&, core::Blackboard& ) {
                // Nothing
            } ) );
    }

    auto DisplayEffectsModule::RegisterMotionBlurrPass( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();

        // https://developer.nvidia.com/gpugems/gpugems3/part-iv-image-effects/chapter-27-motion-blur-post-processing-effect
        graph.AddTask( FGTask::Raster( "MotionBlurr" )
            .Executes( []( RasterContext&, core::Blackboard& ) {
                // Nothing
            } ) );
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

        graph.AddTask( FGTask::Raster( "Vignette_RenderShape" )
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

        {
            const auto& effects{ graph.GetData<DisplayEffectsModuleInfo>() };

            graph.AddTask( FGTask::Raster( "Vignette_Composite" )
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
    }

}// namespace mikoto::renderer