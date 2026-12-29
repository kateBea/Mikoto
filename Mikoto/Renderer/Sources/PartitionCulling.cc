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


#include <EASTL/algorithm.h>

#include <Core/String.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/GeometryTypes.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/PartitionCulling.hh>

namespace mikoto::renderer {

    using namespace core;

    // Parameters::mMode of GeometryPartitions_Comp.slang.
    static constexpr u32 kModeReset{ 0 };
    static constexpr u32 kModeCull{ 1 };
    static constexpr u32 kModeCullHidden{ 2 };

    auto PartitionCulling::Create( FrameGraph &graph, const eastl::string_view name, eastl::string_view group ) -> void {
        static constexpr usize kFirstBytes{ 65'536 };

        mName.assign( name.data(), name.size() );
        mPassGroup.assign( group.data(), group.size() );
        mPartitionCount = 0;
        mViewCount = 0;

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        mPartitions = scene.mPartitionBuffer;
        mPartitionSlots = scene.mPartitionSlotBuffer;

        mList = graph.Create( FGBufferDescription{}
            .SetName( string::Format( "{}_Partitions", mName ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest |
                rhi::BufferUsageFlagsBits::IndirectDraw )
            .SetSizeBytes( kFirstBytes )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( string::Format( "{}_PartitionsPipeline", mName ) )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GeometryPartitions_Comp.slang", FGStageType::eCompute ) );
    }

    auto PartitionCulling::UsePrepare( FGTask &task ) const -> void {
        task.CopyDestination( mList );
    }

    auto PartitionCulling::Prepare( TransferContext &context, const u32 partitions, const u32 views ) -> void {
        mPartitionCount = partitions;
        mViewCount = views;
        context.EnsureBufferCapacity( mList, kGeometryPartitionHeaderBytes + usize{ eastl::max( partitions, 1u ) } * eastl::max( views, 1u ) * sizeof( u32 ) );
    }

    auto PartitionCulling::Register( FrameGraph &graph, const PartitionCullingDescription &description ) -> void {
        mDescription = description;

        auto task{ FGTask::Compute( string::Format( "{}_Partitions", mName ), mPassGroup ) };
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        task.Reads( scene.mSceneBuffer )
            .Reads( mPartitions )
            .Reads( description.mViews )
            .ReadsWrites( mList );

        for ( const auto buffer: description.mReads ) {
            task.Reads( buffer );
        }

        if ( description.mPyramid.mHandle ) {
            task.Reads( description.mPyramid ).Reads( description.mPyramidRecord );
        }

        if ( description.mStatistics.mHandle ) {
            task.ReadsWrites( description.mStatistics );
        }

        // The span is the caller's.
        mDescription.mReads = {};

        graph.AddTask( task.RunsWhen( description.mCondition )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                // Matches Parameters of GeometryPartitions_Comp.slang.
                struct Parameters {
                    u64 mScene{};
                    u64 mViews{};
                    u64 mList{};
                    u64 mStatistics{};
                    u32 mViewStride{};
                    u32 mPartitionCount{};
                    u32 mCapacity{};
                    u32 mMode{};
                };

                Parameters parameters{
                    .mScene = context.GetAddress( blackboard.Get<GeometrySceneInfo>().mSceneBuffer ),
                    .mViews = context.GetAddress( mDescription.mViews ) + mDescription.mViewOffset,
                    .mList = context.GetAddress( mList ),
                    .mStatistics = mDescription.mStatistics.mHandle ? context.GetAddress( mDescription.mStatistics ) : 0,
                    .mViewStride = mDescription.mViewStride,
                    .mPartitionCount = mPartitionCount,
                    .mCapacity = mPartitionCount * mViewCount,
                    .mMode = kModeReset,
                };

                context.Bind( mPipeline );
                context.SetParameters( parameters );
                context.Dispatch( 1, 1, 1 );

                if ( mPartitionCount == 0 || mViewCount == 0 ) {
                    return;
                }

                context.WaitForBufferWrites();
                parameters.mMode = mDescription.mPyramid.mHandle ? kModeCullHidden : kModeCull;
                context.SetParameters( parameters );
                context.Dispatch( ( mPartitionCount + kGeometryCullGroupSize - 1 ) / kGeometryCullGroupSize, mViewCount, 1 );
            } ) );
    }

    auto PartitionCulling::Use( FGTask &task ) const -> void {
        task.IndirectArguments( mList ).Reads( mList ).Reads( mPartitions ).Reads( mPartitionSlots );
    }

    auto PartitionCulling::Dispatch( ComputeContext &context ) const -> void {
        context.DispatchIndirect( mList, 0 );
    }

    auto PartitionCulling::GetList( PassContext &context ) const -> u64 {
        return context.GetAddress( mList );
    }
}// namespace mikoto::renderer
