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

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/PathTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>

namespace mikoto::renderer {

    PathTracingModule::PathTracingModule( rhi::RenderResolution resolution )
        : mRayTracing{ resolution } {
    }

    PathTracingModule::PathTracingModule( core::uint2 dimensions )
        : mRayTracing{ dimensions } {
    }

    auto PathTracingModule::GetRayTracingModule() -> RayTracingModule& {
        return mRayTracing;
    }

    auto PathTracingModule::SetAtmosphere( const AtmosphereData* data,
        const eastl::array<rhi::TextureHandle, 3>& textures ) -> void {
        mRayTracing.SetAtmosphere( data, textures );
    }

    auto PathTracingModule::SetBackground( SceneBackgroundType type, core::f32 blur ) -> void {
        mRayTracing.SetBackground( type, blur );
    }

    auto PathTracingModule::SetEnvironmentFaces( const eastl::array<rhi::TextureHandle, 6>& textures ) -> void {
        mRayTracing.SetEnvironmentFaces( textures );
    }

    auto PathTracingModule::Prepare( FrameGraph& graph, const scene::World* scene, const scene::Camera* camera, const RayTracingConfiguration& settings,
        renderer::rhi::TextureHandle environment, float environmentScale, float exposure, float gamma ) -> void {
        mRayTracing.Prepare( graph, scene, camera, settings, environment, environmentScale, exposure, gamma );
    }

    auto PathTracingModule::RegisterSceneComposite( FrameGraph &graph, FGTextureHandle source, rhi::RenderResolution viewportResolution ) -> void {
        MKT_BEGIN_PROFILER();

        const auto [width, height]{ rhi::InferDimensions( viewportResolution ) };
        auto &info{ graph.GetOrCreate<PathTracingInfo>() };
        info.mSceneColor = graph.Create( FGTextureDescription{}
            .SetName( "PathTracing_SceneColor" )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( rhi::Format::eRGBA16_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource |
                           rhi::TextureUsageFlagsBits::CopySource ) );
        info.mSceneSampler = graph.Create( FGSamplerDescription{}
            .SetName( "PathTracing_SceneSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
        info.mSceneComposite = graph.Create( FGPipelineDescription{}
            .SetName( "PathTracing_SceneComposite" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "FullQuad_Frag.slang", FGStageType::ePixel ) );

        auto &lighting{ graph.GetOrCreate<GeomShadingModuleInfo>() };
        lighting.mColorImage = info.mSceneColor;
        lighting.mRasterColorImage = info.mSceneColor;
        lighting.mRasterDepthImage = graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget;

        // Never draw into the tracer's accumulation or a denoiser output. This
        // copy is rebuilt each frame, so particles/text/wind cannot leave trails
        // or contaminate later samples. Fullscreen sampling also handles differing
        // trace/viewport extents without native API blits or hidden barriers.
        graph.RegisterPass(
            "PathTracing_SceneComposite",
            FGPassType::eGraphics,
            [source]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<PathTracingInfo>() };
                builder.UseResource( source, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( info.mSceneColor, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
            },
            [viewportResolution, source]( CommandContext &context, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<PathTracingInfo>() };
                const auto [width, height]{ rhi::InferDimensions( viewportResolution ) };
                struct Parameters {
                    core::u32 mSource{};
                    core::u32 mSampler{};
                } parameters{
                    .mSource = context.PushSRV( source ),
                    .mSampler = context.PushSampler( info.mSceneSampler ),
                };

                context.PushConstants( parameters );
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( info.mSceneColor, rhi::Color{}, rhi::LoadOp::eClear ) );
                context.SetViewportState( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport{ core::as<core::f32>( width ), core::as<core::f32>( height ) } ) );
                context.BindPipeline( info.mSceneComposite );
                context.Draw( 3 );
                context.EndRender();
            } );
    }

    auto PathTracingModule::ResetAccumulation() -> void {
        mRayTracing.ResetAccumulation();
    }

    auto PathTracingModule::IsReady() const -> bool {
        return mRayTracing.IsReady();
    }

    auto PathTracingModule::GetSampleCount() const -> core::u32 {
        return mRayTracing.GetSampleCount();
    }

    auto PathTracingModule::GetError() const -> const eastl::string& {
        return mRayTracing.GetError();
    }
}
