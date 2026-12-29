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

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

    // Path guiding's resolve ( PathGuiding_Comp.slang ): one thread per slot, in groups of 256.
    static constexpr auto kPathGuidingShader{ "PathGuiding_Comp.slang" };
    static constexpr u32 kPathGuidingGroupSize{ 256 };

    // 2^16 voxels of 8 × 8 directional bins ( base/PathGuiding.slang ): a key, 65 sums and 66 totals
    // ( the bins, their sum, the sample count ) a slot, about 33 MiB in all.
    static constexpr u32 kPathGuidingCapacity{ 1u << 16 };
    static constexpr u32 kPathGuidingBins{ 64 };
    static constexpr usize kPathGuidingKeyBytes{ sizeof( u32 ) };
    static constexpr usize kPathGuidingSumBytes{ ( kPathGuidingBins + 1 ) * sizeof( u32 ) };
    static constexpr usize kPathGuidingTotalBytes{ ( kPathGuidingBins + 2 ) * sizeof( f32 ) };

    auto RayTracingModule::SetPathGuidingEnabled( const bool enabled ) -> void {
        mTracePassUsesPathGuiding = enabled;
    }

    auto RayTracingModule::CreatePathGuidingResources( FrameGraph &graph ) -> void {
        const auto createBuffer{ [&graph]( cstr name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( BufferUsageFlagsBits::Structured ) );
        } };

        mPathGuidingKeys = createBuffer( "PathGuiding_Keys", usize{ kPathGuidingCapacity } * kPathGuidingKeyBytes );
        mPathGuidingSums = createBuffer( "PathGuiding_Sums", usize{ kPathGuidingCapacity } * kPathGuidingSumBytes );
        mPathGuidingBins = createBuffer( "PathGuiding_Bins", usize{ kPathGuidingCapacity } * kPathGuidingTotalBytes );

        mPathGuidingFrameBuffer = graph.Create( FGBufferDescription{}
            .SetName( "PathGuiding_Frame" )
            .SetSizeBytes( sizeof( PathGuidingFrame ) )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );

        // New buffers hold whatever memory they were given: the first frame clears them.
        mPathGuidingFrameCount = 0;
    }

    // The guide learns while the reference accumulation runs, and starts over with it: when the
    // view or the scene changes ( RayTracingModule::ResetAccumulation ) the voxels around the camera
    // move and the light may differ. A reset frame neither guides nor trains; its resolve clears.
    auto RayTracingModule::PreparePathGuidingUpload( TransferContext &context ) -> void {
        if ( !mTracePassUsesPathGuiding ) {
            mFrameConstants.mPathGuiding = 0;
            return;
        }

        const bool reset{ mPathGuidingFrameCount == 0 || mAccumulatedRadianceSamples == 0 };

        mPathGuidingFrame = PathGuidingFrame{
            .mCamera = mFrameConstants.mCamera,
            .mKeys = context.GetAddress( mPathGuidingKeys ),
            .mSums = context.GetAddress( mPathGuidingSums ),
            .mBins = context.GetAddress( mPathGuidingBins ),
            .mCapacity = kPathGuidingCapacity,
            .mFrameIndex = mPathGuidingFrameCount,
            .mReset = reset ? 1u : 0u,
        };

        ++mPathGuidingFrameCount;

        mFrameUploads.UploadValue( mPathGuidingFrameBuffer, 0, mPathGuidingFrame );
        mFrameConstants.mPathGuiding = context.GetAddress( mPathGuidingFrameBuffer );
    }

    // The trace claims slots and adds to the sums, and reads the totals.
    auto RayTracingModule::DeclarePathGuidingBuffers( FGTask &task, const FGPipelineStage stage ) -> void {
        task.Reads( stage, mPathGuidingFrameBuffer )
            .Writes( stage, mPathGuidingKeys )
            .Writes( stage, mPathGuidingSums )
            .Reads( stage, mPathGuidingBins );
    }

    auto RayTracingModule::RegisterPathGuidingPass( FrameGraph &graph ) -> void {
        mPathGuidingPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "PathGuiding_ResolvePipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( kPathGuidingShader, FGStageType::eCompute ) );

        const auto stage{ FGPipelineStage::eComputeShader };
        auto task{ FGTask::Compute( "PathGuiding_Resolve", kPassGroup ) };
        task.Reads( stage, mPathGuidingFrameBuffer )
            .Writes( stage, mPathGuidingKeys )
            .Writes( stage, mPathGuidingSums )
            .Writes( stage, mPathGuidingBins );

        graph.AddTask( task.Executes( [this]( ComputeContext &context, Blackboard & ) {
            context.Bind( mPathGuidingPipeline );
            context.SetParameters( context.GetAddress( mPathGuidingFrameBuffer ) );
            context.Dispatch( kPathGuidingCapacity / kPathGuidingGroupSize, 1, 1 );
        } ) );
    }
}// namespace mikoto::renderer
