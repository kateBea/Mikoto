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

#include <bit>

#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/ClusterLists.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    static constexpr u32 kTilePixels{ 64 };
    static constexpr u32 kSliceCount{ 32 };

    // Reflection captures and other small pictures: fewer pixels share the price of the grid.
    static constexpr u32 kSmallViewPixels{ 512 };
    static constexpr u32 kSmallViewSliceCount{ 16 };

    // Matches kClusterListGroupSize.
    static constexpr u32 kGroupSize{ 64 };

    // Room for two entries per cluster at 1440p; most scenes never need more.
    static constexpr u32 kInitialCapacity{ 65536 };

    static constexpr usize kRangeBytes{ 2 * sizeof( u32 ) };

    // The words of ClusterListStatistics that the passes write.
    static constexpr usize kNeededWord{ 0 };
    static constexpr usize kMostWord{ 1 };
    static constexpr usize kStatisticBytes{ 2 * sizeof( u32 ) };

    static auto GetGroupCount( const u32 lanes ) -> u32 {
        return ( lanes + kGroupSize - 1 ) / kGroupSize;
    }

    auto GetClusterGrid( const uint2 viewSize ) -> uint4 {
        const uint2 tiles{ glm::max( ( viewSize + kTilePixels - 1u ) / kTilePixels, uint2{ 1 } ) };
        const u32 slices{ glm::max( viewSize.x, viewSize.y ) <= kSmallViewPixels ? kSmallViewSliceCount : kSliceCount };

        return { tiles, slices, tiles.x * tiles.y * slices };
    }

    auto ClusterLists::CreateResources( FrameGraph &graph, const eastl::string_view name, eastl::string_view group ) -> void {
        mName.assign( name.data(), name.size() );
        mPassGroup.assign( group.data(), group.size() );
        mCapacity = eastl::max( mCapacity, kInitialCapacity );

        const auto create{ [&]( const char *suffix, const usize bytes, const rhi::BufferUsageFlags usage, const rhi::HeapType heap ) {
            return graph.Create( FGBufferDescription{}
                .SetName( string::Format( "{}_{}", mName, suffix ) )
                .SetSizeBytes( bytes )
                .SetUsage( usage )
                .SetHeapType( heap ) );
        } };

        const auto structured{ rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest };
        mLists = create( "ClusterRanges", kRangeBytes, structured, rhi::HeapType::eDeviceLocal );
        mIndices = create( "ClusterIndices", usize{ mCapacity } * sizeof( u32 ), structured, rhi::HeapType::eDeviceLocal );
        mStatisticsBuffer = create( "ClusterStatistics", kStatisticBytes,
            rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource, rhi::HeapType::eDeviceLocal );
        mReadback = create( "ClusterStatisticsReadback", kStatisticBytes, rhi::BufferUsageFlagsBits::CopyDest, rhi::HeapType::eReadback );
    }

    auto ClusterLists::DeclareResize( FGTask &task ) const -> void {
        task.CopyDestination( mLists )
            .CopyDestination( mIndices );
    }

    auto ClusterLists::Resize( TransferContext &context, const u32 clusterCount ) -> void {
        // Doubling keeps a growing scene from asking for a new buffer every few frames.
        while ( mCapacity < mStatistics.mNeeded + mStatistics.mNeeded / 2 ) {
            mCapacity *= 2;
        }

        ( void )context.EnsureBufferCapacity( mLists, eastl::max( clusterCount, 1u ) * kRangeBytes );
        ( void )context.EnsureBufferCapacity( mIndices, usize{ mCapacity } * sizeof( u32 ) );
    }

    auto ClusterLists::RegisterBinning( FrameGraph &graph, const ClusterBinningDescription &description ) -> void {
        MKT_BEGIN_PROFILER();

        for ( const auto stage: { Stage::eClear, Stage::eCount, Stage::eAllocate, Stage::eFill } ) {
            RegisterStage( graph, stage, description );
        }

        if ( description.mIsSorted ) {
            RegisterStage( graph, Stage::eSort, description );
        }

        auto copy{ FGTask::Transfer( string::Format( "{}_ClusterStatistics", mName ), mPassGroup )
            .CopySource( mStatisticsBuffer )
            .CopyDestination( mReadback )
            .KeepAlive() };

        if ( description.mRunsWhen ) {
            copy.RunsWhen( description.mRunsWhen );
        }

        graph.AddTask( copy.Executes( [this]( TransferContext &context, Blackboard & ) {
            context.CopyBuffer( mStatisticsBuffer, mReadback );
        } ) );

        graph.RegisterReadback( [this, itemCount = description.mItemCount]( Blackboard &, const FGResourceManager &manager ) {
            const auto *words{ static_cast<const u32 *>( manager.GetBufferMappedAddress( mReadback ) ) };

            // Without items the passes may not have run, and the words are old.
            if ( words && itemCount() > 0 ) {
                mStatistics = { .mNeeded = words[kNeededWord], .mMostInCluster = words[kMostWord], .mCapacity = mCapacity };
            }
            else {
                mStatistics = { .mCapacity = mCapacity };
            }
        }, true );
    }

    auto ClusterLists::RegisterStage( FrameGraph &graph, const Stage stage, const ClusterBinningDescription &description ) -> void {
        static constexpr const char *kNames[]{ "ClearClusters", "CountInClusters", "AllocateClusters", "FillClusters", "SortClusters" };
        static constexpr const char *kShaders[]{ "ClusterListClear_Comp.slang", nullptr, "ClusterListAllocate_Comp.slang", nullptr, "ClusterListSort_Comp.slang" };

        const auto index{ static_cast<usize>( stage ) };
        const auto name{ string::Format( "{}_{}", mName, kNames[index] ) };
        const bool isBinning{ stage == Stage::eCount || stage == Stage::eFill };

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( isBinning ? description.mShader : kShaders[index], FGStageType::eCompute ) ) };

        auto task{ FGTask::Compute( name, mPassGroup ) };
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };

        if ( stage == Stage::eSort ) {
            task.Reads( mLists );
        }
        else {
            task.Writes( mLists );
        }

        if ( stage == Stage::eFill || stage == Stage::eSort ) {
            task.Writes( mIndices );
        }

        if ( stage == Stage::eClear || stage == Stage::eAllocate ) {
            task.Writes( mStatisticsBuffer );
        }

        if ( isBinning ) {
            task.Reads( prepass.mClusterBounds )
                .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
                .Reads( description.mItems );
            description.mReads( task );
        }

        if ( description.mRunsWhen ) {
            task.RunsWhen( description.mRunsWhen );
        }

        graph.AddTask( task.Executes( [this, stage, pipeline, isBinning, items = description.mItems, itemCount = description.mItemCount]( ComputeContext &context, Blackboard &blackboard ) {
            const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };

            // Matches ClusterListParameters in base/ClusterLists_Helpers.slang. A pass names only what it uses.
            struct Parameters {
                u64 mLists{};
                u64 mIndices{};
                u64 mStatistics{};
                u64 mBounds{};
                u64 mCamera{};
                u64 mItems{};
                uint4 mGrid{};
                u32 mItemCount{};
                u32 mCapacity{};
                u32 mIsFilling{};
            } parameters{
                .mLists = context.GetAddress( mLists ),
                .mGrid = prepass.mClusterGrid,
                .mItemCount = itemCount(),
                .mCapacity = mCapacity,
                .mIsFilling = stage == Stage::eFill ? 1u : 0u,
            };

            if ( stage == Stage::eFill || stage == Stage::eSort ) {
                parameters.mIndices = context.GetAddress( mIndices );
            }

            if ( stage == Stage::eClear || stage == Stage::eAllocate ) {
                parameters.mStatistics = context.GetAddress( mStatisticsBuffer );
            }

            if ( isBinning ) {
                parameters.mBounds = context.GetAddress( prepass.mClusterBounds );
                parameters.mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData );
                parameters.mItems = context.GetAddress( items );
            }

            // One lane per item and slice, or one per cluster. Clearing has to happen without items too.
            const auto lanes{ isBinning ? parameters.mItemCount * parameters.mGrid.z : parameters.mGrid.w };

            if ( lanes == 0 || ( stage != Stage::eClear && parameters.mItemCount == 0 ) ) {
                return;
            }

            context.SetParameters( parameters );
            context.Bind( pipeline );
            context.Dispatch( GetGroupCount( lanes ), 1, 1 );
        } ) );
    }

    auto ClusterLists::DeclareReads( FGTask &task ) const -> void {
        task.Reads( mLists )
            .Reads( mIndices );
    }

    auto ClusterLists::GetLists() const -> FGBufferHandle {
        return mLists;
    }

    auto ClusterLists::GetIndices() const -> FGBufferHandle {
        return mIndices;
    }

    auto ClusterLists::GetCapacity() const -> u32 {
        return mCapacity;
    }

    auto ClusterLists::GetStatistics() const -> const ClusterListStatistics & {
        return mStatistics;
    }
}
