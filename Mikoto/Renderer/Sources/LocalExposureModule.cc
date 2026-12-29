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
#include <Renderer/ForwardRenderer/Passes/LocalExposureModule.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    // Matches LocalExposure_Comp.slang and base/LocalExposure.slang.
    static constexpr u32 kGroupSize{ 4 };
    static constexpr u32 kPixelStride{ 2 };
    static constexpr u32 kLayers{ 32 };
    static constexpr u32 kNumbersPerCell{ 2 };

    // The picture's height in tiles, so that a picture of any size looks the same.
    static constexpr u32 kRows{ 16 };

    /** LocalExposure_Comp.slang's kStage*. */
    enum class LocalExposureStage : u32 {
        eClear,
        eGather,
        eBlur,
    };

    struct LocalExposureParameters {
        u64 mCells{};
        u32 mSource{};
        u32 mTarget{};
        uint3 mGridSize{};
        LocalExposureStage mStage{};
        glm::ivec3 mDirection{};
        u32 mReadsCells{};
        u32 mTileSize{};
    };

    static auto GetGroups( const uint3 &size ) -> uint3 {
        return ( size + kGroupSize - 1u ) / kGroupSize;
    }

    auto LocalExposureModule::RegisterPasses( FrameGraph &graph, const uint2 &size, const FGTextureHandle picture ) -> void {
        const auto tileSize{ glm::max( ( size.y + kRows - 1 ) / kRows, kPixelStride ) };
        const uint3 gridSize{ ( size + tileSize - 1u ) / tileSize, kLayers };

        auto &info{ graph.GetOrCreate<LocalExposureModuleInfo>() };
        info.mTiles = float2{ size } / static_cast<f32>( tileSize );

        info.mCells = graph.Create( FGBufferDescription{}
            .SetName( "LocalExposure_Cells" )
            .SetSizeBytes( gridSize.x * gridSize.y * gridSize.z * kNumbersPerCell * sizeof( u32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured ) );

        const auto createGrid{ [&]( const cstr name ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( gridSize.x )
                .SetHeight( gridSize.y )
                .SetDepth( gridSize.z )
                .SetDimensions( rhi::TextureDimension::eTexture3D )
                .SetFormat( rhi::Format::eRGBA16_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
        } };

        info.mGrid = createGrid( "LocalExposure_Grid" );
        info.mScratch = createGrid( "LocalExposure_Scratch" );
        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "LocalExposure_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "LocalExposure_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "LocalExposure_Comp.slang", FGStageType::eCompute ) ) };

        const auto runs{ [&graph] {
            const auto &settings{ graph.GetData<PostProcessModuleInfo>().mExposureSettings };
            return settings.mLocalShadows > 0.0f || settings.mLocalHighlights > 0.0f;
        } };

        const LocalExposureParameters common{
            .mGridSize = gridSize,
            .mTileSize = tileSize,
        };

        graph.AddTask( FGTask::Compute( "LocalExposure_Clear", kPassGroup )
            .Writes( info.mCells )
            .RunsWhen( runs )
            .Executes( [pipeline, common]( ComputeContext &context, Blackboard &blackboard ) {
                auto parameters{ common };
                parameters.mCells = context.GetAddress( blackboard.Get<LocalExposureModuleInfo>().mCells );
                parameters.mStage = LocalExposureStage::eClear;

                context.Bind( pipeline );
                context.SetParameters( parameters );

                const auto groups{ GetGroups( parameters.mGridSize ) };
                context.Dispatch( groups.x, groups.y, groups.z );
            } ) );

        graph.AddTask( FGTask::Compute( "LocalExposure_Gather", kPassGroup )
            .Reads( picture )
            .Writes( info.mCells )
            .RunsWhen( runs )
            .Executes( [pipeline, common, size, picture]( ComputeContext &context, Blackboard &blackboard ) {
                auto parameters{ common };
                parameters.mCells = context.GetAddress( blackboard.Get<LocalExposureModuleInfo>().mCells );
                parameters.mStage = LocalExposureStage::eGather;
                parameters.mSource = context.GetSRV( picture );

                context.Bind( pipeline );
                context.SetParameters( parameters );

                // A group's four layers each take a quarter of its rows.
                static constexpr uint2 kGroupPixels{ kGroupSize * kPixelStride, kGroupSize * kGroupSize * kPixelStride };
                const auto groups{ ( size + kGroupPixels - 1u ) / kGroupPixels };
                context.Dispatch( groups.x, groups.y, 1 );
            } ) );

        // Along every axis in turn.
        struct Blur {
            cstr mName{};
            FGTextureHandle mTarget{};
            glm::ivec3 mDirection{};
        };

        const Blur blurs[]{
            { "LocalExposure_BlurAcross", info.mGrid, { 1, 0, 0 } },
            { "LocalExposure_BlurDown", info.mScratch, { 0, 1, 0 } },
            { "LocalExposure_BlurLayers", info.mGrid, { 0, 0, 1 } },
        };

        for ( const auto &blur: blurs ) {
            const bool readsCells{ &blur == blurs };
            const auto source{ blur.mTarget.mHandle == info.mGrid.mHandle ? info.mScratch : info.mGrid };

            auto task{ FGTask::Compute( blur.mName, kPassGroup ) };
            task.Writes( blur.mTarget );

            if ( readsCells ) {
                task.Reads( info.mCells );
            } else {
                task.Reads( source );
            }

            graph.AddTask( task
                .RunsWhen( runs )
                .Executes( [pipeline, common, blur, source, readsCells]( ComputeContext &context, Blackboard &blackboard ) {
                    auto parameters{ common };
                    parameters.mStage = LocalExposureStage::eBlur;
                    parameters.mTarget = context.GetUAV( blur.mTarget );
                    parameters.mDirection = blur.mDirection;
                    parameters.mReadsCells = readsCells ? 1u : 0u;

                    if ( readsCells ) {
                        parameters.mCells = context.GetAddress( blackboard.Get<LocalExposureModuleInfo>().mCells );
                    } else {
                        parameters.mSource = context.GetSRV( source );
                    }

                    context.Bind( pipeline );
                    context.SetParameters( parameters );

                    const auto groups{ GetGroups( parameters.mGridSize ) };
                    context.Dispatch( groups.x, groups.y, groups.z );
                } ) );
        }
    }
}
