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

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/SmaaModule.hh>
#include <Renderer/ForwardRenderer/Passes/TonemapModule.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    // Matches kImageGroupWidth and kImageGroupHeight in base/ShaderConstants.slang.
    static constexpr u32 kImageGroupSide{ 8 };

    static auto CreateComputePipeline( FrameGraph &graph, cstr name, cstr shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    static auto DispatchOver( ComputeContext &context, uint2 size ) -> void {
        const auto groups{ ( size + kImageGroupSide - 1u ) / kImageGroupSide };
        context.Dispatch( groups.x, groups.y, 1 );
    }

    static auto GetImageDescription( cstr name, uint2 size, rhi::Format format ) -> FGTextureDescription {
        return FGTextureDescription{}
            .SetName( name )
            .SetWidth( size.x )
            .SetHeight( size.y )
            .SetFormat( format )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess );
    }

    SmaaModule::SmaaModule( const rhi::RenderResolution resolution )
        : mSize{ rhi::GetRenderDimensions( resolution ) } {
    }

    auto SmaaModule::RegisterPasses( FrameGraph &graph, const DisplayEncoding encoding ) -> void {
        MKT_BEGIN_PROFILER();

        const bool isPq{ encoding == DisplayEncoding::ePq };
        auto &picture{ graph.GetOrCreate<GeomShadingModuleInfo>().mTonemapColor };
        const auto source{ picture };

        mEdges = graph.CreateTransient( GetImageDescription( "Smaa_Edges", mSize, rhi::Format::eRG8_UNORM ) );
        mWeights = graph.CreateTransient( GetImageDescription( "Smaa_Weights", mSize, rhi::Format::eRGBA8_UNORM ) );
        const auto output{ graph.Create( GetImageDescription( "Smaa_Color", mSize, isPq ? rhi::Format::eR10G10B10A2_UNORM : rhi::Format::eRGBA8_UNORM )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess | rhi::TextureUsageFlagsBits::RenderTarget ) ) };

        const auto edgePipeline{ CreateComputePipeline( graph, "Smaa_EdgePipeline", "SmaaEdges_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Smaa_Edges", kPassGroup )
            .Reads( source )
            .Writes( mEdges )
            .Executes( [this, source, edgePipeline, isPq]( ComputeContext &context, Blackboard & ) {
                // Matches SmaaParameters in SmaaEdges_Comp.slang.
                struct Parameters {
                    uint2 mSize{};
                    u32 mColor{};
                    u32 mOutput{};
                    f32 mThreshold{};
                };

                context.Bind( edgePipeline );
                context.SetParameters( Parameters{
                    .mSize = mSize,
                    .mColor = context.GetSRV( source ),
                    .mOutput = context.GetUAV( mEdges ),
                    .mThreshold = isPq ? kSmaaPqThreshold : kSmaaThreshold,
                } );
                DispatchOver( context, mSize );
            } ) );

        const auto weightPipeline{ CreateComputePipeline( graph, "Smaa_WeightPipeline", "SmaaWeights_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Smaa_Weights", kPassGroup )
            .Reads( mEdges )
            .Writes( mWeights )
            .Executes( [this, weightPipeline]( ComputeContext &context, Blackboard & ) {
                // Matches SmaaParameters in SmaaWeights_Comp.slang.
                struct Parameters {
                    uint2 mSize{};
                    u32 mEdges{};
                    u32 mOutput{};
                };

                context.Bind( weightPipeline );
                context.SetParameters( Parameters{
                    .mSize = mSize,
                    .mEdges = context.GetSRV( mEdges ),
                    .mOutput = context.GetUAV( mWeights ),
                } );
                DispatchOver( context, mSize );
            } ) );

        const auto blendPipeline{ CreateComputePipeline( graph, "Smaa_BlendPipeline", "SmaaBlend_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Smaa_Blend", kPassGroup )
            .Reads( source )
            .Reads( mWeights )
            .Writes( output )
            .Executes( [this, source, output, blendPipeline, isPq]( ComputeContext &context, Blackboard & ) {
                // Matches SmaaParameters in SmaaBlend_Comp.slang.
                struct Parameters {
                    uint2 mSize{};
                    u32 mColor{};
                    u32 mWeights{};
                    u32 mOutput{};
                    u32 mIsSrgb{};
                };

                context.Bind( blendPipeline );
                context.SetParameters( Parameters{
                    .mSize = mSize,
                    .mColor = context.GetSRV( source ),
                    .mWeights = context.GetSRV( mWeights ),
                    .mOutput = context.GetUAV( output ),
                    .mIsSrgb = isPq ? 0u : 1u,
                } );
                DispatchOver( context, mSize );
            } ) );

        picture = output;
    }
}
