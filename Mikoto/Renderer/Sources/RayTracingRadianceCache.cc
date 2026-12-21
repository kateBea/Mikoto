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

    // The radiance cache ( RadianceCache_Comp.slang ): one compute shader, two passes chosen by macro.
    static constexpr auto kRadianceCacheShader{ "RadianceCache_Comp.slang" };
    static constexpr auto kRadianceCachePassMacro{ "MKT_RADIANCE_CACHE_PASS" };
    static constexpr auto kRadianceCacheUpdatePass{ "0" };
    static constexpr auto kRadianceCacheResolvePass{ "1" };

    // The shader's groups: update paths one per kRadianceCacheUpdateBlock² pixels in 8 × 8 groups,
    // the resolve one thread per slot in groups of 256.
    static constexpr u32 kRadianceCacheUpdateBlock{ 5 };
    static constexpr u32 kRadianceCacheUpdateGroupSize{ 8 };
    static constexpr u32 kRadianceCacheResolveGroupSize{ 256 };

    // 2^22 slots, SHaRC's baseline for most scenes: 4 + 16 + 16 bytes a slot, 144 MiB in all.
    static constexpr u32 kRadianceCacheCapacity{ 1u << 22 };
    static constexpr usize kRadianceCacheKeyBytes{ sizeof( u32 ) };
    static constexpr usize kRadianceCacheSumBytes{ 4 * sizeof( u32 ) };
    static constexpr usize kRadianceCacheEntryBytes{ 4 * sizeof( f32 ) };

    auto RayTracingModule::SetRadianceCacheEnabled( const bool enabled ) -> void {
        mTracePassUsesRadianceCache = enabled;
    }

    auto RayTracingModule::CreateRadianceCacheResources( FrameGraph &graph ) -> void {
        const auto createBuffer{ [&graph]( cstr name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( BufferUsageFlagsBits::Structured ) );
        } };

        mRadianceCacheKeys = createBuffer( "RadianceCache_Keys", usize{ kRadianceCacheCapacity } * kRadianceCacheKeyBytes );
        mRadianceCacheSums = createBuffer( "RadianceCache_Sums", usize{ kRadianceCacheCapacity } * kRadianceCacheSumBytes );
        mRadianceCacheEntries = createBuffer( "RadianceCache_Entries", usize{ kRadianceCacheCapacity } * kRadianceCacheEntryBytes );

        mRadianceCacheFrameBuffer = graph.Create( FGBufferDescription{}
            .SetName( "RadianceCache_Frame" )
            .SetSizeBytes( sizeof( RadianceCacheFrame ) )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );

        // New buffers hold whatever memory they were given: the first frame clears them.
        mRadianceCacheFrameCount = 0;
    }

    // This frame's record. The first frame after the buffers are made, and the first after the
    // scene's geometry changes, resets every slot instead of updating; the trace then has no cache.
    auto RayTracingModule::PrepareRadianceCacheUpload( TransferContext &context ) -> void {
        if ( !mTracePassUsesRadianceCache || !mReconstructionPipeline.mHandle ) {
            mFrameConstants.mRadianceCache = 0;
            return;
        }

        const bool reset{ mRadianceCacheFrameCount == 0 || mRadianceCacheGeometryRevision != mGeometryRevision };

        mRadianceCacheFrame = RadianceCacheFrame{
            .mCamera = mFrameConstants.mCamera,
            .mKeys = context.GetAddress( mRadianceCacheKeys ),
            .mSums = context.GetAddress( mRadianceCacheSums ),
            .mEntries = context.GetAddress( mRadianceCacheEntries ),
            .mCapacity = kRadianceCacheCapacity,
            .mFrameIndex = mRadianceCacheFrameCount,
            .mReset = reset ? 1u : 0u,
        };

        mRadianceCacheGeometryRevision = mGeometryRevision;
        ++mRadianceCacheFrameCount;

        mFrameUploads.UploadValue( mRadianceCacheFrameBuffer, 0, mRadianceCacheFrame );

        // The address reaches the passes either way; the trace only queries a cache that has data.
        mFrameConstants.mRadianceCache = context.GetAddress( mRadianceCacheFrameBuffer );
    }

    auto RayTracingModule::DeclareRadianceCacheBuffers( FGTask &task, const FGPipelineStage stage, const bool writes ) -> void {
        task.Reads( stage, mRadianceCacheFrameBuffer );

        if ( writes ) {
            task.Writes( stage, mRadianceCacheKeys )
                .Writes( stage, mRadianceCacheSums )
                .Writes( stage, mRadianceCacheEntries );
        }
        else {
            task.Reads( stage, mRadianceCacheKeys ).Reads( stage, mRadianceCacheEntries );
        }
    }

    auto RayTracingModule::RegisterRadianceCachePasses( FrameGraph &graph, const bool atmosphere ) -> void {
        const auto createPipeline{ [&graph]( cstr name, cstr pass ) {
            return graph.Create( FGPipelineDescription{}
                .SetName( name )
                .SetPipelineType( PipelineType::eCompute )
                .PushShader( kRadianceCacheShader, FGStageType::eCompute )
                .AddMacro( kRadianceCachePassMacro, pass ) );
        } };

        mRadianceCacheUpdatePipeline = createPipeline( "RadianceCache_UpdatePipeline", kRadianceCacheUpdatePass );
        mRadianceCacheResolvePipeline = createPipeline( "RadianceCache_ResolvePipeline", kRadianceCacheResolvePass );

        const auto stage{ FGPipelineStage::eComputeShader };

        // Sparse update paths through the path tracer.
        auto update{ FGTask::Compute( "RadianceCache_Update" ) };
        DeclareSceneReads( update, stage, graph, atmosphere, true );
        DeclareRadianceCacheBuffers( update, stage, true );

        graph.AddTask( update.Executes( [this]( ComputeContext &context, Blackboard & ) {
            if ( !mCanTraceFrame || mRadianceCacheFrame.mReset != 0 ) {
                return;
            }

            const auto blocks{ ( mDimensions + uint2{ kRadianceCacheUpdateBlock - 1 } ) / kRadianceCacheUpdateBlock };
            const auto groups{ ( blocks + uint2{ kRadianceCacheUpdateGroupSize - 1 } ) / kRadianceCacheUpdateGroupSize };
            context.Bind( mRadianceCacheUpdatePipeline );
            context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
            context.Dispatch( groups.x, groups.y, 1 );
        } ) );

        // Every slot: blend, age and free, or clear on a reset frame.
        auto resolve{ FGTask::Compute( "RadianceCache_Resolve" ) };
        resolve.Reads( stage, mFrameConstantsBuffer );
        DeclareRadianceCacheBuffers( resolve, stage, true );

        graph.AddTask( resolve.Executes( [this]( ComputeContext &context, Blackboard & ) {
            context.Bind( mRadianceCacheResolvePipeline );
            context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
            context.Dispatch( kRadianceCacheCapacity / kRadianceCacheResolveGroupSize, 1, 1 );
        } ) );
    }
}// namespace mikoto::renderer
