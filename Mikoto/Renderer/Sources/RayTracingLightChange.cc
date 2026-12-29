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

// Where light changed since the last frame ( DenoiserLightChange_Comp ), so a denoiser forgets its past there
// and nowhere else.

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/DenoiserModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

    static constexpr u32 kLightProbeGroupSize{ 8 };

    // LightProbe in the shader: a ray, its pixel and frame, and the light it found.
    static constexpr usize kLightProbeBytes{ 48 };

    static auto GetBlockCount( const uint2 dimensions ) -> uint2 {
        return ( dimensions + uint2{ kLightProbeBlock - 1 } ) / kLightProbeBlock;
    }

    auto RayTracingModule::SetLightChangeEnabled( const bool enabled ) -> void {
        mTracePassFindsLightChange = enabled;
    }

    auto RayTracingModule::CreateLightProbes( FrameGraph &graph ) -> void {
        const auto blocks{ GetBlockCount( mDimensions ) };

        mLightProbes = graph.Create( FGBufferDescription{}
            .SetName( "Denoiser_LightProbes" )
            .SetSizeBytes( usize{ blocks.x } * blocks.y * kLightProbeBytes )
            .SetUsage( BufferUsageFlagsBits::Structured ) );

        mHasLightProbes = false;
    }

    auto RayTracingModule::CreateLightChangeImage( FrameGraph &graph ) -> void {
        const auto blocks{ GetBlockCount( GetFrameDimensions() ) };

        mLightChange = graph.Create( FGTextureDescription{}
            .SetName( "Denoiser_LightChange" )
            .SetWidth( blocks.x )
            .SetHeight( blocks.y )
            .SetFormat( Format::eRG16_FLOAT )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
    }

    auto RayTracingModule::RegisterLightChangePass( FrameGraph &graph, const bool atmosphere ) -> void {
        FGPipelineDescription pipeline{};
        pipeline.SetName( "Denoiser_LightChangePipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "DenoiserLightChange_Comp.slang", FGStageType::eCompute );
        AddFeatureMacro( pipeline );
        mLightChangePipeline = graph.Create( pipeline );

        auto task{ FGTask::Compute( "Denoiser_LightChange", DenoiserModule::kPassGroup ) };
        DeclareSceneReads( task, FGPipelineStage::eComputeShader, graph, atmosphere, mTracePassUsesPathTracing );
        task.Writes( mLightProbes )
            .Writes( mLightChange );

        graph.AddTask( task.Executes( [this]( ComputeContext &context, Blackboard & ) {
            if ( !IsTracing() ) {
                return;
            }

            const auto groups{ ( GetBlockCount( GetFrameDimensions() ) + uint2{ kLightProbeGroupSize - 1 } ) / kLightProbeGroupSize };
            context.Bind( mLightChangePipeline );
            context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
            context.Dispatch( groups.x, groups.y, 1 );
            mHasLightProbes = true;
        } ) );
    }
}// namespace mikoto::renderer
