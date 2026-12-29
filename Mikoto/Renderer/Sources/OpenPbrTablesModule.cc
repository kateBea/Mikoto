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

#include <Logging/Logger.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/OpenPbrTablesModule.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    // OpenPbrTables_Comp.slang's group: 4 x 4 x 4 covers a 32-entry table in whole groups.
    static constexpr u32 kGroupSize{ 4 };

    // Names in material::OpenPbrTable order.
    static constexpr cstr kTableNames[material::kOpenPbrTableCount]{
        "OpenPbr_IdealDielectricEnergyComplement",
        "OpenPbr_IdealDielectricAverageEnergyComplement",
        "OpenPbr_IdealDielectricReflectionRatio",
        "OpenPbr_OpaqueDielectricEnergyComplement",
        "OpenPbr_OpaqueDielectricAverageEnergyComplement",
        "OpenPbr_IdealMetalEnergyComplement",
        "OpenPbr_IdealMetalAverageEnergyComplement",
        "OpenPbr_FuzzLtc",
    };

    auto OpenPbrTablesModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        if ( graph.Exists<OpenPbrTablesInfo>() ) {
            return;
        }

        material::OpenPbrTables tables{};

        try {
            tables = material::LoadOpenPbrTables();
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "OpenPBR tables: {}", error.what() );
            return;
        }

        auto &info{ graph.GetOrCreate<OpenPbrTablesInfo>() };

        info.mSource = graph.Create( FGBufferDescription{}
            .SetName( "OpenPbr_TableSource" )
            .SetSizeBytes( tables.mValues.size() * sizeof( f32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured )
            .SetInitialData( memory::BufferSpanHandle::New( tables.mValues.data(), tables.mValues.size() * sizeof( f32 ) ) ) );

        for ( u32 table{}; table < material::kOpenPbrTableCount; ++table ) {
            const auto &shape{ tables.mShapes[table] };
            const bool volume{ shape.mDepth > 1 };

            info.mTables[table] = graph.Create( FGTextureDescription{}
                .SetName( kTableNames[table] )
                .SetWidth( shape.mWidth )
                .SetHeight( shape.mHeight )
                .SetDepth( shape.mDepth )
                .SetDimensions( volume ? rhi::TextureDimension::eTexture3D : rhi::TextureDimension::eTexture2D )
                .SetFormat( shape.mChannels > 1 ? rhi::Format::eRGBA32_FLOAT : rhi::Format::eR32_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
        }

        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "OpenPbr_TableSampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        info.mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "OpenPbr_TablesPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "OpenPbrTables_Comp.slang", FGStageType::eCompute ) );

        auto task{ FGTask::Compute( "OpenPbr_UnpackTables", kPassGroup ) };
        task.Reads( info.mSource );

        for ( const auto table: info.mTables ) {
            task.Writes( table );
        }

        // Nothing reads the tables until the OpenPBR shading paths arrive: keep the pass alive so
        // they are on the GPU, and checked, from the start.
        task.KeepAlive().Executes( [shapes = tables.mShapes]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<OpenPbrTablesInfo>() };

                // Mirrors OpenPbrTables_Comp.slang's Parameters.
                struct Parameters {
                    u32 mSource{};
                    u32 mOffset{};
                    u32 mChannels{};
                    u32 mOutput{};
                    uint3 mSize{};
                    u32 mVolume{};
                };

                context.Bind( data.mPipeline );

                for ( u32 table{}; table < material::kOpenPbrTableCount; ++table ) {
                    const auto &shape{ shapes[table] };
                    const uint3 size{ shape.mWidth, shape.mHeight, shape.mDepth };

                    context.SetParameters( Parameters{
                        .mSource = context.GetSRV( data.mSource ),
                        .mOffset = static_cast<u32>( shape.mOffset ),
                        .mChannels = shape.mChannels,
                        .mOutput = context.GetUAV( data.mTables[table] ),
                        .mSize = size,
                        .mVolume = shape.mDepth > 1 ? 1u : 0u,
                    } );

                    const auto groups{ ( size + uint3{ kGroupSize - 1 } ) / uint3{ kGroupSize } };
                    context.Dispatch( groups.x, groups.y, groups.z );
                }
            } );

        graph.AddTask( eastl::move( task ) );
        graph.SetExecutionPolicy( "OpenPbr_UnpackTables", FGExecutionPolicy::eOnce );
    }
}// namespace mikoto::renderer
