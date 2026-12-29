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
#include <Renderer/ForwardRenderer/Passes/DepthOfFieldModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/MotionBlurModule.hh>
#include <Renderer/ForwardRenderer/Passes/TemporalModule.hh>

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

    // base/MotionBlur_Helpers.slang.
    static constexpr u32 kTileSide{ 32 };

    MotionBlurModule::MotionBlurModule( const rhi::RenderResolution resolution )
        : mSize{ rhi::GetRenderDimensions( resolution ) } {
    }

    auto MotionBlurModule::SetShutter( const f32 share ) -> void {
        mShutter = share;
    }

    auto MotionBlurModule::GetTileCount() const -> uint2 {
        return ( mSize + kTileSide - 1u ) / kTileSide;
    }

    auto MotionBlurModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        const auto motion{ graph.GetData<TemporalModuleInfo>().mMotion };
        const auto tiles{ GetTileCount() };
        mTiles = graph.CreateTransient( FGTextureDescription{}
            .SetName( "MotionBlur_Tiles" )
            .SetWidth( tiles.x )
            .SetHeight( tiles.y )
            .SetFormat( rhi::Format::eRG16_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );

        const auto tilePipeline{ CreateComputePipeline( graph, "MotionBlur_TilePipeline", "MotionBlurTiles_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "MotionBlur_Tiles", kPassGroup )
            .Reads( motion )
            .Writes( mTiles )
            .Executes( [this, motion, tilePipeline]( ComputeContext &context, Blackboard & ) {
                // Matches MotionBlurParameters in MotionBlurTiles_Comp.slang.
                struct Parameters {
                    uint2 mSize{};
                    u32 mMotion{};
                    u32 mOutput{};
                    f32 mShutter{};
                };

                context.Bind( tilePipeline );
                context.SetParameters( Parameters{
                    .mSize = mSize,
                    .mMotion = context.GetSRV( motion ),
                    .mOutput = context.GetUAV( mTiles ),
                    .mShutter = mShutter,
                } );
                DispatchOver( context, GetTileCount() );
            } ) );

        // Later passes draw over the result and read it back.
        auto &color{ graph.GetOrCreate<DepthOfFieldModuleInfo>().mColor };
        const auto source{ color };
        const auto output{ graph.Create( FGTextureDescription{}
            .SetName( "MotionBlur_Color" )
            .SetWidth( mSize.x )
            .SetHeight( mSize.y )
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess | rhi::TextureUsageFlagsBits::RenderTarget |
                       rhi::TextureUsageFlagsBits::CopySource ) ) };
        const auto pipeline{ CreateComputePipeline( graph, "MotionBlur_Pipeline", "MotionBlur_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "MotionBlur", kPassGroup )
            .Reads( source )
            .Reads( motion )
            .Reads( mTiles )
            .Writes( output )
            .Executes( [this, motion, source, output, pipeline]( ComputeContext &context, Blackboard & ) {
                // Matches MotionBlurParameters in MotionBlur_Comp.slang.
                struct Parameters {
                    uint2 mSize{};
                    u32 mColor{};
                    u32 mMotion{};
                    u32 mTiles{};
                    u32 mOutput{};
                    f32 mShutter{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mSize = mSize,
                    .mColor = context.GetSRV( source ),
                    .mMotion = context.GetSRV( motion ),
                    .mTiles = context.GetSRV( mTiles ),
                    .mOutput = context.GetUAV( output ),
                    .mShutter = mShutter,
                } );
                DispatchOver( context, mSize );
            } ) );

        color = output;
    }
}
