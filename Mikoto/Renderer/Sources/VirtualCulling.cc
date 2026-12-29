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

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/VirtualCulling.hh>
#include <Renderer/VirtualGeometry/ViewScale.hh>

namespace mikoto::renderer {

    using namespace core;

    // As in base/VirtualCulling.slang.
    static constexpr u32 kRounds{ 10 };
    static constexpr u32 kHeadGroups{ 2 * kRounds };
    static constexpr u32 kHeadCount{ kHeadGroups + 2 };
    static constexpr u32 kDrawLater{ 0 };
    static constexpr u32 kDrawStatistics{ 1 };
    static constexpr u32 kDrawLists{ 2 };
    static constexpr u32 kHeadBytes{ 16 };
    static constexpr u32 kEntryBytes{ 2 * sizeof( u32 ) };
    static constexpr u32 kNodeParts{ 3 };
    static constexpr u32 kLightBit{ 1u << 0 };

    // Pixels across. Triangles of a cluster below it are about 4 wide, where hardware starts to waste most of its work.
    static constexpr f32 kSmallSize{ 32.0f };

    static constexpr u32 kThreads{ kGeometryCullGroupSize };
    static constexpr u32 kWordBits{ 32 };

    // Lists never get longer than this; what doesn't fit isn't drawn.
    static constexpr u32 kMostEntries{ 1u << 20 };

    /** VirtualCullView of base/VirtualCulling.slang. */
    struct alignas( 16 ) VirtualCullView {
        GeometryCullView mView{};
        float4 mEye{};
        f32 mPixelScale{};
        u32 mSkipsTurned{};
        u64 mPreviousHiZ{};
    };

    /** VirtualCullFrame of base/VirtualCulling.slang. */
    struct alignas( 16 ) VirtualCullFrame {
        u64 mScene{};
        u64 mViews{};
        u64 mNodes{};
        u64 mGroups{};
        u64 mClusters{};
        u64 mHeads{};
        u64 mDraws{};
        u64 mWanted{};

        u32 mNodeCapacity{};
        u32 mGroupCapacity{};
        u32 mClusterCapacity{};
        u32 mLaterCapacity{};

        u32 mViewCount{};
        u32 mPadding0{};
        u32 mPhases{};
        u32 mGroupCount{};

        u32 mFlags{};
        u32 mListsPerView{};
        f32 mSmallSize{};
        u32 mPadding1{};

        u64 mPartitions{};
        u64 mMarks{};
    };

    /** VirtualCullParameters of base/VirtualCulling.slang. */
    struct VirtualCullParameters {
        u64 mFrame{};
        u32 mPhase{};
        u32 mRound{};
    };

    static constexpr usize kHistoryOffset{ sizeof( VirtualCullFrame ) };
    static constexpr usize kViewsOffset{ kHistoryOffset + sizeof( GeometryHiZFrame ) };
    MKT_STATIC_ASSERT( kViewsOffset % 16 == 0, "Views start at a multiple of 16 bytes." );

    static auto GetGroups( const u32 count, const u32 size ) -> u32 {
        return ( count + size - 1 ) / size;
    }

    auto VirtualCulling::SetWorld( GeometryWorld *world ) -> void {
        mWorld = world;
    }

    auto VirtualCulling::SetViewSource( ViewSource source ) -> void {
        mSource = eastl::move( source );
    }

    auto VirtualCulling::SetReads( const eastl::span<const FGBufferHandle> buffers ) -> void {
        mReads.assign( buffers.begin(), buffers.end() );
    }

    auto VirtualCulling::SetMarks( const FGBufferHandle marks ) -> void {
        mMarks = marks;
    }

    auto VirtualCulling::SetCondition( eastl::function<bool()> condition ) -> void {
        mCondition = eastl::move( condition );
    }

    auto VirtualCulling::SetOcclusion( const FGTextureHandle pyramid, const FGBufferHandle record, HistorySource source ) -> void {
        mPyramid = pyramid;
        mPyramidRecord = record;
        mHistory = eastl::move( source );
    }

    auto VirtualCulling::SetSkipsTurned( const bool enabled ) -> void {
        mSkipsTurned = enabled;
    }

    auto VirtualCulling::IsActive() const -> bool {
        return mWorld && mWorld->mClusters.HasMeshes() && ( !mCondition || mCondition() );
    }

    auto VirtualCulling::GetPhaseCount() const -> u32 {
        return mHasOcclusion ? 2u : 1u;
    }

    auto VirtualCulling::ListsSmall() const -> bool {
        return mListsSmall;
    }

    auto VirtualCulling::GetListsPerView() const -> u32 {
        return mListsSmall ? 3u : 2u;
    }

    auto VirtualCulling::GetList( const VirtualPhase phase, const u32 view, const VirtualList list ) const -> u32 {
        return ( static_cast<u32>( phase ) * static_cast<u32>( mViews.size() ) + view ) * GetListsPerView() + static_cast<u32>( list );
    }

    auto VirtualCulling::GetArguments( const VirtualPhase phase, const u32 view, const VirtualList list ) const -> u32 {
        return ( kDrawLists + GetList( phase, view, list ) ) * kHeadBytes;
    }

    auto VirtualCulling::GetFirstEntry( const VirtualPhase phase, const u32 view, const VirtualList list ) const -> u32 {
        return GetList( phase, view, list ) * mCapacities.mClusters;
    }

    auto VirtualCulling::GetClusters( PassContext &context, const VirtualPhase phase, const u32 view, const VirtualList list ) const -> u64 {
        return context.GetAddress( mClusters ) + usize{ GetFirstEntry( phase, view, list ) } * kEntryBytes;
    }

    auto VirtualCulling::GetHead( PassContext &context, const VirtualPhase phase, const u32 view, const VirtualList list ) const -> u64 {
        return context.GetAddress( mDraws ) + GetArguments( phase, view, list );
    }

    auto VirtualCulling::GetAllClusters() const -> FGBufferHandle {
        return mClusters;
    }

    auto VirtualCulling::GetCapacity() const -> u32 {
        return mCapacities.mClusters;
    }

    auto VirtualCulling::GetCounts() const -> const VirtualCullCounts & {
        return mCounts;
    }

    auto VirtualCulling::GetWorldStatistics() const -> VirtualGeometryStatistics {
        return mWorld ? mWorld->mClusters.GetStatistics() : VirtualGeometryStatistics{};
    }

    auto VirtualCulling::GetMeshMemory() const -> GeometryArenaMemory {
        return mWorld ? mWorld->mArena.GetMemory() : GeometryArenaMemory{};
    }

    // ------------------------------------------------------------------------------------
    // Registration
    // ------------------------------------------------------------------------------------

    auto VirtualCulling::Register( FrameGraph &graph, const VirtualCullingDescription &description ) -> void {
        mName.assign( description.mName.data(), description.mName.size() );
        mPassGroup.assign( description.mPassGroup.data(), description.mPassGroup.size() );
        mMaximumViews = eastl::min( description.mMaximumViews, kGeometryMaxLightViews );
        mHasOcclusion = description.mHasOcclusion;
        mListsSmall = description.mListsSmall;
        mIsLight = description.mIsLight;
        mIsFirst = true;

        const auto create{ [&]( const eastl::string_view name, const usize bytes, const rhi::BufferUsageFlags usage, const rhi::HeapType heap = rhi::HeapType::eDeviceLocal ) {
            return graph.Create( FGBufferDescription{}
                .SetName( string::Format( "{}_{}", mName, name ) )
                .SetSizeBytes( bytes )
                .SetUsage( usage )
                .SetHeapType( heap ) );
        } };
        const auto createPipeline{ [&]( const eastl::string_view name, const eastl::string_view shader ) {
            return graph.Create( FGPipelineDescription{}
                .SetName( string::Format( "{}_{}Pipeline", mName, name ) )
                .SetPipelineType( rhi::PipelineType::eCompute )
                .PushShader( shader, FGStageType::eCompute ) );
        } };

        const rhi::BufferUsageFlags records{ rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest };
        constexpr usize kFirstBytes{ 65'536 };
        constexpr usize kHeadsBytes{ kHeadCount * kHeadBytes };
        constexpr usize kWantedBytes{ kVirtualMaxWorldGroups / 8 };
        const usize drawsBytes{ usize{ kDrawLists + GetListsPerView() * GetPhaseCount() * mMaximumViews } * kHeadBytes };

        mFrame = create( "Frame", kViewsOffset + mMaximumViews * sizeof( VirtualCullView ), records );
        mNodes = create( "Nodes", kFirstBytes, records );
        mGroups = create( "Groups", kFirstBytes, records );
        mClusters = create( "Clusters", kFirstBytes, records );
        mHeads = create( "Heads", kHeadsBytes, records | rhi::BufferUsageFlagsBits::IndirectDraw );
        mDraws = create( "Draws", drawsBytes, records | rhi::BufferUsageFlagsBits::IndirectDraw );
        mWanted = create( "Wanted", kWantedBytes, records );
        mHeadsReadback = create( "HeadsReadback", kHeadsBytes, rhi::BufferUsageFlagsBits::CopyDest, rhi::HeapType::eReadback );
        mDrawsReadback = create( "DrawsReadback", drawsBytes, rhi::BufferUsageFlagsBits::CopyDest, rhi::HeapType::eReadback );
        mWantedReadback = create( "WantedReadback", kWantedBytes, rhi::BufferUsageFlagsBits::CopyDest, rhi::HeapType::eReadback );

        mPartitions.Create( graph, mName, mPassGroup );
        mResetPipeline = createPipeline( "Reset", "VirtualReset_Comp.slang" );
        mInstancePipeline = createPipeline( "Instances", "VirtualInstances_Comp.slang" );
        mNodePipeline = createPipeline( "Nodes", "VirtualNodes_Comp.slang" );
        mClusterPipeline = createPipeline( "Clusters", "VirtualClusters_Comp.slang" );

        if ( mHasOcclusion ) {
            mLaterPipeline = createPipeline( "Later", "VirtualLater_Comp.slang" );
        }

        auto upload{ FGTask::Transfer( string::Format( "{}_Upload", mName ), mPassGroup ) };
        upload.CopyDestination( mFrame ).CopyDestination( mNodes ).CopyDestination( mGroups ).CopyDestination( mClusters );
        mPartitions.UsePrepare( upload );

        // The views come from CPU state that pass prepares.
        if ( description.mAfter.mHandle ) {
            upload.CopySource( description.mAfter );
        }

        graph.AddTask( upload.RunsWhen( [this] { return IsActive(); } )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                Upload( context, blackboard );
            } ) );

        mPartitions.Register( graph, PartitionCullingDescription{
            .mViews = mFrame,
            .mViewOffset = kViewsOffset,
            .mViewStride = sizeof( VirtualCullView ),
            .mReads = { mReads.data(), mReads.size() },
            .mCondition = [this] { return IsActive(); },
        } );
    }

    auto VirtualCulling::RegisterPhase( FrameGraph &graph, const VirtualPhase phase ) -> void {
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto *phaseName{ phase == VirtualPhase::eFirst ? "" : "Again" };

        // Down the trees to the groups.
        {
            auto task{ FGTask::Compute( string::Format( "{}_Groups{}", mName, phaseName ), mPassGroup ) };
            UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );
            task.Reads( scene.mVirtualNodeBuffer )
                .Reads( mFrame )
                .ReadsWrites( mHeads )
                .ReadsWrites( mNodes )
                .Writes( mGroups )
                .ReadsWrites( mDraws )
                .ReadsWrites( mWanted );

            if ( phase == VirtualPhase::eFirst ) {
                mPartitions.Use( task );

                if ( mMarks.mHandle ) {
                    task.Reads( mMarks );
                }
            }

            if ( mHasOcclusion ) {
                task.Reads( mPyramid ).Reads( mPyramidRecord );
            }

            for ( const auto buffer: mReads ) {
                task.Reads( buffer );
            }

            graph.AddTask( task.RunsWhen( [this] { return IsActive(); } )
                .Executes( [this, phase]( ComputeContext &context, Blackboard & ) {
                    Traverse( context, phase );
                } ) );
        }

        // Their clusters.
        auto task{ FGTask::Compute( string::Format( "{}_Clusters{}", mName, phaseName ), mPassGroup ) };
        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );
        task.Reads( mFrame )
            .Reads( mGroups )
            .Reads( mHeads )
            .IndirectArguments( mHeads )
            .ReadsWrites( mDraws )
            .ReadsWrites( mClusters );

        if ( mHasOcclusion ) {
            task.Reads( mPyramid ).Reads( mPyramidRecord );
        }

        for ( const auto buffer: mReads ) {
            task.Reads( buffer );
        }

        graph.AddTask( task.RunsWhen( [this] { return IsActive(); } )
            .Executes( [this, phase]( ComputeContext &context, Blackboard & ) {
                if ( mViews.empty() ) {
                    return;
                }

                if ( phase == VirtualPhase::eSecond ) {
                    Dispatch( context, mLaterPipeline, phase, 0, { GetGroups( mCapacities.mLater, kThreads ), 1, 1 } );
                }

                context.Bind( mClusterPipeline );
                context.SetParameters( VirtualCullParameters{ .mFrame = context.GetAddress( mFrame ), .mPhase = static_cast<u32>( phase ) } );
                context.DispatchIndirect( mHeads, ( kHeadGroups + static_cast<u32>( phase ) ) * kHeadBytes );
            } ) );
    }

    auto VirtualCulling::RegisterReadback( FrameGraph &graph ) -> void {
        graph.AddTask( FGTask::Transfer( string::Format( "{}_Copy", mName ), mPassGroup )
            .CopySource( mHeads )
            .CopySource( mDraws )
            .CopySource( mWanted )
            .CopyDestination( mHeadsReadback )
            .CopyDestination( mDrawsReadback )
            .CopyDestination( mWantedReadback )
            .KeepAlive()
            .RunsWhen( [this] { return IsActive(); } )
            .Executes( [this]( TransferContext &context, Blackboard & ) {
                context.CopyBuffer( mHeads, mHeadsReadback );
                context.CopyBuffer( mDraws, mDrawsReadback );
                context.CopyBuffer( mWanted, mWantedReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &, const FGResourceManager &manager ) {
            ReadBack( manager );
        }, true );
    }

    // ------------------------------------------------------------------------------------
    // A frame
    // ------------------------------------------------------------------------------------

    auto VirtualCulling::Upload( TransferContext &context, Blackboard &blackboard ) -> void {
        MKT_BEGIN_PROFILER();

        const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
        mViews.clear();
        mCapacities = mWantedCapacities;

        if ( scene.mMeshesVisible ) {
            mSource( mViews );
        }

        mViews.resize( eastl::min<usize>( mViews.size(), mMaximumViews ) );
        mGroupCount = mWorld->mClusters.GetGroupCapacity();
        mPartitions.Prepare( context, scene.mPartitionCount, static_cast<u32>( mViews.size() ) );

        if ( mViews.empty() ) {
            return;
        }

        const auto viewCount{ static_cast<u32>( mViews.size() ) };
        const auto lists{ usize{ GetListsPerView() } * GetPhaseCount() * viewCount };
        context.EnsureBufferCapacity( mNodes, usize{ kNodeParts } * mCapacities.mNodes * kEntryBytes );
        context.EnsureBufferCapacity( mGroups, usize{ mCapacities.mGroups } * kEntryBytes );
        context.EnsureBufferCapacity( mClusters, ( lists * mCapacities.mClusters + ( mHasOcclusion ? mCapacities.mLater : 0 ) ) * kEntryBytes );

        const auto address{ context.GetAddress( mFrame ) };
        const bool hasHistory{ mHasOcclusion && mHistory };

        context.UploadValue( mFrame, 0, VirtualCullFrame{
            .mScene = context.GetAddress( scene.mSceneBuffer ),
            .mViews = address + kViewsOffset,
            .mNodes = context.GetAddress( mNodes ),
            .mGroups = context.GetAddress( mGroups ),
            .mClusters = context.GetAddress( mClusters ),
            .mHeads = context.GetAddress( mHeads ),
            .mDraws = context.GetAddress( mDraws ),
            .mWanted = context.GetAddress( mWanted ),
            .mNodeCapacity = mCapacities.mNodes,
            .mGroupCapacity = mCapacities.mGroups,
            .mClusterCapacity = mCapacities.mClusters,
            .mLaterCapacity = mCapacities.mLater,
            .mViewCount = viewCount,
            .mPhases = GetPhaseCount(),
            .mGroupCount = mGroupCount,
            .mFlags = mIsLight ? kLightBit : 0u,
            .mListsPerView = GetListsPerView(),
            .mSmallSize = mListsSmall ? kSmallSize : 0.0f,
            .mPartitions = mPartitions.GetList( context ),
            .mMarks = mMarks.mHandle ? context.GetAddress( mMarks ) : 0,
        } );

        if ( hasHistory ) {
            context.UploadValue( mFrame, kHistoryOffset, mHistory( context ) );
        }

        eastl::vector<VirtualCullView> views{};

        for ( auto view: mViews ) {
            view.mLodError *= mWorld->mClusters.GetErrorScale();
            view.mHiZFrame = mHasOcclusion ? context.GetAddress( mPyramidRecord ) : 0;
            const auto scale{ GetViewScale( view ) };
            views.push_back( VirtualCullView{
                .mView = view,
                .mEye = scale.mEye,
                .mPixelScale = scale.mPixelScale,
                .mSkipsTurned = mSkipsTurned ? 1u : 0u,
                .mPreviousHiZ = hasHistory ? address + kHistoryOffset : 0,
            } );
        }

        context.UploadArray( mFrame, kViewsOffset, views );
    }

    auto VirtualCulling::Dispatch( ComputeContext &context, const FGPipelineHandle pipeline, const VirtualPhase phase, const u32 round, const uint3 &groups ) const -> void {
        context.Bind( pipeline );
        context.SetParameters( VirtualCullParameters{
            .mFrame = context.GetAddress( mFrame ),
            .mPhase = static_cast<u32>( phase ),
            .mRound = round,
        } );
        context.Dispatch( groups.x, groups.y, groups.z );
    }

    auto VirtualCulling::Traverse( ComputeContext &context, const VirtualPhase phase ) const -> void {
        if ( mViews.empty() ) {
            return;
        }

        if ( phase == VirtualPhase::eFirst ) {
            const auto words{ GetGroups( mGroupCount, kWordBits ) };
            const auto heads{ kDrawLists + GetListsPerView() * GetPhaseCount() * static_cast<u32>( mViews.size() ) };
            Dispatch( context, mResetPipeline, phase, 0, { GetGroups( eastl::max( words, eastl::max( heads, kHeadCount ) ), kThreads ), 1, 1 } );
            context.WaitForBufferWrites();
            context.Bind( mInstancePipeline );
            context.SetParameters( VirtualCullParameters{ .mFrame = context.GetAddress( mFrame ), .mPhase = static_cast<u32>( phase ) } );
            mPartitions.Dispatch( context );
            context.WaitForBufferWrites();
        }

        // One more for those that are tested again: they start with themselves instead of their children.
        for ( u32 round{}; round < eastl::min( mWorld->mClusters.GetDepth() + 1, kRounds ); ++round ) {
            Dispatch( context, mNodePipeline, phase, round, { GetGroups( mCapacities.mNodes, kThreads ), 1, 1 } );
            context.WaitForBufferWrites();
        }
    }

    auto VirtualCulling::ReadBack( const FGResourceManager &manager ) -> void {
        const auto *heads{ static_cast<const uint4 *>( manager.GetBufferMappedAddress( mHeadsReadback ) ) };
        const auto *draws{ static_cast<const uint4 *>( manager.GetBufferMappedAddress( mDrawsReadback ) ) };
        const auto *wanted{ static_cast<const u32 *>( manager.GetBufferMappedAddress( mWantedReadback ) ) };

        if ( !heads || !draws || !wanted || !IsActive() || mViews.empty() ) {
            mCounts = {};
            return;
        }

        // The first time nothing has been copied yet.
        if ( mIsFirst ) {
            mIsFirst = false;
            return;
        }

        const auto grow{ []( u32 &capacity, const u32 count ) {
            while ( capacity < count && capacity < kMostEntries ) {
                capacity *= 2;
            }
        } };

        for ( u32 head{}; head < kHeadGroups; ++head ) {
            grow( mWantedCapacities.mNodes, heads[head].w );
        }

        for ( u32 head{ kHeadGroups }; head < kHeadCount; ++head ) {
            grow( mWantedCapacities.mGroups, heads[head].w );
        }

        for ( u32 list{}; list < GetListsPerView() * GetPhaseCount() * static_cast<u32>( mViews.size() ); ++list ) {
            grow( mWantedCapacities.mClusters, draws[kDrawLists + list].w );
        }

        grow( mWantedCapacities.mLater, draws[kDrawLater].w );
        mCounts = VirtualCullCounts{ .mClusters = draws[kDrawStatistics].y, .mTriangles = draws[kDrawStatistics].x };
        mWorld->mClusters.Request( { wanted, GetGroups( eastl::min( mGroupCount, kVirtualMaxWorldGroups ), kWordBits ) } );
    }

    auto VirtualCulling::Use( FGTask &task, const FGPipelineStage stage ) const -> void {
        task.IndirectArguments( mDraws ).Reads( stage, mDraws ).Reads( stage, mClusters );
    }

    auto VirtualCulling::Draw( RasterContext &context, const VirtualPhase phase, const u32 view, const VirtualList list ) const -> void {
        if ( view < mViews.size() ) {
            context.DispatchMeshIndirect( mDraws, GetArguments( phase, view, list ) );
        }
    }

    auto VirtualCulling::Draw( ComputeContext &context, const VirtualPhase phase, const u32 view, const VirtualList list ) const -> void {
        if ( view < mViews.size() ) {
            context.DispatchIndirect( mDraws, GetArguments( phase, view, list ) );
        }
    }
}// namespace mikoto::renderer
