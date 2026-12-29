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

// Bakes probe volumes ( ProbeVolumeWorld ) with the path tracer's rays, over many frames of whichever view
// traces rays.

#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/ProbeVolumes/ProbeVolumeWorld.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

    // Rays a bake sends in one frame: the editor stays usable beside it.
    static constexpr u32 kBakeRaysPerFrame{ 131072 };
    static constexpr u32 kProbesPerFrame{ kBakeRaysPerFrame / kProbeRaysPerFrame };
    static constexpr u32 kProbeBakeGroupSize{ 64 };

    static_assert( sizeof( ProbeBakeSum ) == 5 * sizeof( float4 ) );

    auto RayTracingModule::SetProbeBakeEnabled( const bool enabled ) -> void {
        mTracePassBakesProbes = enabled;
    }

    // The bake this view traces: another view may have taken it.
    auto RayTracingModule::FindProbeBake( WorldRenderState *world ) const -> ProbeVolumeBake * {
        auto *probes{ world ? world->FindExtension<ProbeVolumeWorld>() : nullptr };
        auto *bake{ probes ? probes->GetBake() : nullptr };
        return bake && ( !bake->mTracer || bake->mTracer == this ) ? bake : nullptr;
    }

    auto RayTracingModule::ReleaseProbeBake() -> void {
        if ( auto *bake{ FindProbeBake( mWorldState.GetPtr() ) } ) {
            bake->mTracer = nullptr;
        }
    }

    // Before the graph runs: what this frame does for the bake.
    auto RayTracingModule::PrepareProbeBake() -> void {
        auto *bake{ mTracePassBakesProbes ? FindProbeBake( mWorldState.GetPtr() ) : nullptr };
        const auto volume{ bake ? bake->mRequest.mVolume : 0 };

        // Another bake, or one that began in a view that is gone, starts from its first ray.
        if ( mBakedVolume != volume || !bake || bake->mPositions.size() != mBakedProbeCount ) {
            mBakedVolume = volume;
            mBakedProbeCount = bake ? bake->mPositions.size() : 0;
            mBakeStage = bake ? ProbeBakeStage::eUpload : ProbeBakeStage::eIdle;

            if ( bake ) {
                bake->mTracer = this;
                bake->mNextProbe = 0;
                bake->mRays = 0;
            }
        }

        if ( mBakeStage == ProbeBakeStage::eTrace && bake->IsTraced() ) {
            mBakeStage = ProbeBakeStage::eCopy;
            mProbeBakeGraph->RegisterReadback( [this, volume]( Blackboard &, const FGResourceManager &resources ) {
                const auto *sums{ static_cast<const ProbeBakeSum *>( resources.GetBufferMappedAddress( mProbeBakeReadback ) ) };

                if ( const auto *finished{ FindProbeBake( mWorldState.GetPtr() ) }; !sums || !finished || finished->mRequest.mVolume != volume ) {
                    return;
                }

                mWorldState->GetExtension<ProbeVolumeWorld>().FinishBake( { sums, mBakedProbeCount } );
                mBakedVolume = 0;
                mBakedProbeCount = 0;
                mBakeStage = ProbeBakeStage::eIdle;
            } );
        }
    }

    auto RayTracingModule::CreateProbeBakeResources( FrameGraph &graph ) -> void {
        const auto buffer{ [&graph]( cstr name, const usize bytes, const BufferUsageFlags usage, const HeapType heap ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( usage )
                .SetHeapType( heap ) );
        } };

        const BufferUsageFlags uploaded{ BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest };
        mProbeBakeFrameBuffer = buffer( "ProbeBake_Frame", sizeof( ProbeBakeFrame ), uploaded, HeapType::eDeviceLocal );
        mProbeBakePositions = buffer( "ProbeBake_Positions", sizeof( float4 ), uploaded, HeapType::eDeviceLocal );
        mProbeBakeSums = buffer( "ProbeBake_Sums", sizeof( ProbeBakeSum ), uploaded | BufferUsageFlagsBits::CopySource, HeapType::eDeviceLocal );
        mProbeBakeReadback = buffer( "ProbeBake_Readback", sizeof( ProbeBakeSum ), BufferUsageFlagsBits::CopyDest, HeapType::eReadback );

        // New buffers: a bake starts over.
        mProbeBakeGraph = &graph;
        mBakedVolume = 0;
        mBakedProbeCount = 0;
        mMostBakedProbes = 1;
        mBakeStage = ProbeBakeStage::eIdle;
    }

    auto RayTracingModule::RegisterProbeBakePasses( FrameGraph &graph, const bool atmosphere ) -> void {
        FGPipelineDescription pipeline{};
        pipeline.SetName( "ProbeBake_Pipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "ProbeBake_Comp.slang", FGStageType::eCompute );
        AddFeatureMacro( pipeline );
        mProbeBakePipeline = graph.Create( pipeline );

        const auto stage{ FGPipelineStage::eComputeShader };
        auto task{ FGTask::Compute( "ProbeBake_Trace", kPassGroup ) };
        DeclareSceneReads( task, stage, graph, atmosphere, false );
        task.Reads( stage, mProbeBakePositions )
            .Reads( stage, mProbeBakeFrameBuffer )
            .Writes( stage, mProbeBakeSums )
            .KeepAlive()
            .RunsWhen( [this] { return mBakeStage == ProbeBakeStage::eTrace; } );

        graph.AddTask( task.Executes( [this]( ComputeContext &context, Blackboard & ) {
            auto *bake{ FindProbeBake( mWorldState.GetPtr() ) };

            if ( !IsTracing() || !bake || mProbeBakeFrame.mProbeCount == 0 ) {
                return;
            }

            context.Bind( mProbeBakePipeline );
            context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
            context.Dispatch( ( mProbeBakeFrame.mProbeCount + kProbeBakeGroupSize - 1 ) / kProbeBakeGroupSize, 1, 1 );
            bake->mNextProbe += mProbeBakeFrame.mProbeCount;

            if ( bake->mNextProbe >= bake->mPositions.size() ) {
                bake->mNextProbe = 0;
                bake->mRays += kProbeRaysPerFrame;
            }
        } ) );

        graph.AddTask( FGTask::Transfer( "ProbeBake_Copy", kPassGroup )
            .CopySource( mProbeBakeSums )
            .CopyDestination( mProbeBakeReadback )
            .KeepAlive()
            .RunsWhen( [this] { return mBakeStage == ProbeBakeStage::eCopy; } )
            .Executes( [this]( TransferContext &context, Blackboard & ) {
                ( void )context.EnsureBufferCapacity( mProbeBakeReadback, mMostBakedProbes * sizeof( ProbeBakeSum ) );
                context.CopyBuffer( mProbeBakeSums, mProbeBakeReadback );
                mBakeStage = ProbeBakeStage::eWait;
            } ) );
    }

    auto RayTracingModule::PrepareProbeBakeUpload( TransferContext &context ) -> void {
        mProbeBakeFrame = {};
        mFrameConstants.mProbeBake = 0;
        const auto *bake{ FindProbeBake( mWorldState.GetPtr() ) };

        if ( !bake || mBakeStage == ProbeBakeStage::eIdle || mBakeStage == ProbeBakeStage::eCopy || mBakeStage == ProbeBakeStage::eWait ) {
            return;
        }

        if ( mBakeStage == ProbeBakeStage::eUpload ) {
            mMostBakedProbes = eastl::max( mMostBakedProbes, bake->mPositions.size() );
            ( void )context.EnsureBufferCapacity( mProbeBakePositions, mMostBakedProbes * sizeof( float4 ) );
            ( void )context.EnsureBufferCapacity( mProbeBakeSums, mMostBakedProbes * sizeof( ProbeBakeSum ) );
            context.UploadArray( mProbeBakePositions, 0, bake->mPositions );
            mBakeStage = ProbeBakeStage::eTrace;
        }

        mProbeBakeFrame = ProbeBakeFrame{
            .mPositions = context.GetAddress( mProbeBakePositions ),
            .mSums = context.GetAddress( mProbeBakeSums ),
            .mFirstProbe = bake->mNextProbe,
            .mProbeCount = eastl::min( static_cast<u32>( bake->mPositions.size() ) - bake->mNextProbe, kProbesPerFrame ),
            .mRays = kProbeRaysPerFrame,
            .mRaysBefore = bake->mRays,
        };
        context.UploadValue( mProbeBakeFrameBuffer, 0, mProbeBakeFrame );
        mFrameConstants.mProbeBake = context.GetAddress( mProbeBakeFrameBuffer );
    }
}// namespace mikoto::renderer
