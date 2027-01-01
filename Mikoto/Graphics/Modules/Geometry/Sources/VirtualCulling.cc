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

#include <glm/glm.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/GeometryTypes.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/MeshDetail.hh>
#include <Graphics/Modules/Geometry/VirtualCulling.hh>

namespace mikoto::graphics {

    using namespace core;

    // =================================================
    // Instances by place
    // =================================================

    static constexpr u32 kNowhere{ ~0u };
    static constexpr u32 kWaiting{ kNowhere - 1 };

    // Sorted anew once this many instances, or this share of all, are out of order; not more often than every so many updates.
    static constexpr u32 kLeastDisorder{ 256 };
    static constexpr u32 kDisorderShare{ 4 };
    static constexpr u32 kUpdatesBetweenSorts{ 120 };

    // A partition this many times as large as it was sorted has lost its order.
    static constexpr f32 kMostGrowth{ 2.0f };

    // The key: a class of size above a place on a curve through space ( Morton's ), 10 bits along each axis.
    static constexpr u32 kAxisBits{ 10 };
    static constexpr u32 kSizeShift{ 3 * kAxisBits };
    static constexpr u32 kSizeClasses{ 32 };
    static constexpr u32 kInfiniteClass{ kSizeClasses };

    static constexpr u8 kBoxMark{ 1 };
    static constexpr u8 kSlotsMark{ 2 };

    // Puts two zeros between each of the lowest ten bits.
    static auto Spread( u32 value ) -> u32 {
        value = ( value | ( value << 16 ) ) & 0x030000FFu;
        value = ( value | ( value << 8 ) ) & 0x0300F00Fu;
        value = ( value | ( value << 4 ) ) & 0x030C30C3u;
        return ( value | ( value << 2 ) ) & 0x09249249u;
    }

    // Four times as large, one class up. A house among pebbles would make their partition as large as itself.
    static auto GetSizeClass( const float3 &extent ) -> u32 {
        const auto largest{ glm::max( extent.x, glm::max( extent.y, extent.z ) ) };
        const auto power{ glm::log2( glm::max( largest, eastl::numeric_limits<f32>::min() ) ) * 0.5f + static_cast<f32>( kSizeClasses ) * 0.5f };
        return static_cast<u32>( glm::clamp( power, 0.0f, static_cast<f32>( kSizeClasses - 1 ) ) );
    }

    static auto GetSize( const GeometryInstancePartition &partition ) -> f32 {
        return glm::length( partition.mExtent );
    }

    // Uploads runs of neighboring rows, and forgets them.
    template<typename Visit>
    static auto TakeRuns( eastl::vector<u32> &rows, Visit &&visit ) -> void {
        eastl::sort( rows.begin(), rows.end() );

        for ( usize first{}; first < rows.size(); ) {
            usize count{ 1 };

            while ( first + count < rows.size() && rows[first + count] == rows[first] + count ) {
                ++count;
            }

            visit( usize{ rows[first] }, count );
            first += count;
        }

        rows.clear();
    }

    auto InstancePartitions::Clear() -> void {
        mPartitions.clear();
        mSlots.clear();
        mPlaces.clear();
        mWaiting.clear();
        mSizes.clear();
        mChangedBoxes.clear();
        mChangedSlots.clear();
        mMarks.clear();
        mCount = 0;
        mOpen[0] = kNowhere;
        mOpen[1] = kNowhere;
        mDisorder = 0;
        mUpdatesSinceSort = kUpdatesBetweenSorts;
    }

    auto InstancePartitions::Has( const u32 slot ) const -> bool {
        return slot < mPlaces.size() && mPlaces[slot] != kNowhere;
    }

    auto InstancePartitions::GetCount() const -> u32 {
        return static_cast<u32>( mPartitions.size() );
    }

    auto InstancePartitions::Add( const u32 slot ) -> void {
        if ( Has( slot ) ) {
            return;
        }

        if ( slot >= mPlaces.size() ) {
            mPlaces.resize( usize{ slot } + 1, kNowhere );
        }

        mPlaces[slot] = kWaiting;
        mWaiting.push_back( slot );
        ++mCount;
    }

    auto InstancePartitions::Remove( const u32 slot ) -> void {
        if ( !Has( slot ) ) {
            return;
        }

        const auto place{ mPlaces[slot] };
        mPlaces[slot] = kNowhere;
        --mCount;

        if ( place == kWaiting ) {
            return;
        }

        // The last of the partition takes its place.
        const auto number{ place / kGeometryPartitionSize };
        auto &partition{ mPartitions[number] };
        const auto last{ mSlots[usize{ number } * kGeometryPartitionSize + --partition.mCount] };
        mSlots[place] = last;

        if ( last != slot ) {
            mPlaces[last] = place;
        }

        ++mDisorder;
        MarkSlots( number );
        MarkBox( number );
    }

    auto InstancePartitions::Move( const u32 slot ) -> void {
        if ( Has( slot ) && mPlaces[slot] != kWaiting ) {
            MarkBox( mPlaces[slot] / kGeometryPartitionSize );
        }
    }

    auto InstancePartitions::MarkBox( const u32 partition ) -> void {
        if ( ( mMarks[partition] & kBoxMark ) == 0 ) {
            mMarks[partition] |= kBoxMark;
            mChangedBoxes.push_back( partition );
        }
    }

    auto InstancePartitions::MarkSlots( const u32 partition ) -> void {
        if ( ( mMarks[partition] & kSlotsMark ) == 0 ) {
            mMarks[partition] |= kSlotsMark;
            mChangedSlots.push_back( partition );
        }
    }

    auto InstancePartitions::Open() -> u32 {
        mPartitions.emplace_back();
        mSizes.push_back( 0.0f );
        mMarks.push_back( 0 );
        mSlots.resize( mSlots.size() + kGeometryPartitionSize, 0u );
        return static_cast<u32>( mPartitions.size() ) - 1;
    }

    auto InstancePartitions::Place( const u32 slot, const bool isFinite ) -> void {
        auto &open{ mOpen[isFinite ? 1 : 0] };

        if ( open == kNowhere || mPartitions[open].mCount == kGeometryPartitionSize ) {
            open = Open();
        }

        const auto place{ open * kGeometryPartitionSize + mPartitions[open].mCount++ };
        mSlots[place] = slot;
        mPlaces[slot] = place;
        ++mDisorder;
        MarkSlots( open );
        MarkBox( open );
    }

    auto InstancePartitions::Measure( const u32 number, const BoundsSource &bounds ) -> void {
        auto &partition{ mPartitions[number] };
        float3 low{ eastl::numeric_limits<f32>::max() };
        float3 high{ -eastl::numeric_limits<f32>::max() };
        partition.mFlags = 0;

        for ( u32 index{}; index < partition.mCount; ++index ) {
            const auto box{ bounds( mSlots[usize{ number } * kGeometryPartitionSize + index] ) };
            low = glm::min( low, box.mCenter - box.mExtent );
            high = glm::max( high, box.mCenter + box.mExtent );
            partition.mFlags |= box.mIsFinite ? 0u : kGeometryPartitionUnboundedBit;
        }

        partition.mCenter = partition.mCount > 0 ? ( low + high ) * 0.5f : float3{};
        partition.mExtent = partition.mCount > 0 ? ( high - low ) * 0.5f : float3{};
    }

    auto InstancePartitions::Update( const BoundsSource &bounds ) -> void {
        ++mUpdatesSinceSort;

        const auto waiting{ static_cast<u32>( mWaiting.size() ) };
        const auto allowed{ eastl::max( mCount / kDisorderShare, kLeastDisorder ) };

        if ( mDisorder + waiting > allowed && mUpdatesSinceSort > kUpdatesBetweenSorts ) {
            Sort( bounds );
            return;
        }

        for ( const auto slot: mWaiting ) {
            // It may have gone again, or be in the list twice.
            if ( mPlaces[slot] == kWaiting ) {
                Place( slot, bounds( slot ).mIsFinite );
            }
        }

        mWaiting.clear();

        for ( const auto partition: mChangedBoxes ) {
            Measure( partition, bounds );
            auto &size{ mSizes[partition] };

            if ( size > 0.0f && GetSize( mPartitions[partition] ) > size * kMostGrowth ) {
                mDisorder += mPartitions[partition].mCount;
                size = 0.0f;
            }
        }
    }

    auto InstancePartitions::Sort( const BoundsSource &bounds ) -> void {
        MKT_PROFILE_NAMED( "InstancePartitionsSort" );

        eastl::vector<u32> slots{};
        eastl::vector<Bounds> boxes{};
        slots.reserve( mCount );
        boxes.reserve( mCount );
        float3 low{ eastl::numeric_limits<f32>::max() };
        float3 high{ -eastl::numeric_limits<f32>::max() };

        for ( u32 slot{}; slot < mPlaces.size(); ++slot ) {
            if ( mPlaces[slot] == kNowhere ) {
                continue;
            }

            slots.push_back( slot );
            boxes.push_back( bounds( slot ) );

            if ( boxes.back().mIsFinite ) {
                low = glm::min( low, boxes.back().mCenter );
                high = glm::max( high, boxes.back().mCenter );
            }
        }

        constexpr auto kLargest{ static_cast<f32>( ( 1u << kAxisBits ) - 1 ) };
        const auto range{ glm::max( high - low, float3{ eastl::numeric_limits<f32>::min() } ) };
        const auto side{ glm::max( range.x, glm::max( range.y, range.z ) ) };
        eastl::vector<eastl::pair<u64, u32>> order{};
        order.reserve( slots.size() );

        for ( u32 index{}; index < slots.size(); ++index ) {
            const auto &box{ boxes[index] };
            u64 key{ u64{ kInfiniteClass } << kSizeShift };

            if ( box.mIsFinite ) {
                const auto place{ glm::uvec3{ glm::clamp( ( box.mCenter - low ) / side * kLargest, float3{ 0.0f }, float3{ kLargest } ) } };
                key = ( u64{ GetSizeClass( box.mExtent ) } << kSizeShift ) | Spread( place.x ) | ( Spread( place.y ) << 1 ) | ( Spread( place.z ) << 2 );
            }

            order.emplace_back( key, index );
        }

        eastl::sort( order.begin(), order.end() );

        mPartitions.clear();
        mSlots.clear();
        mSizes.clear();
        mMarks.clear();
        mChangedBoxes.clear();
        mChangedSlots.clear();
        mWaiting.clear();
        mOpen[0] = kNowhere;
        mOpen[1] = kNowhere;

        u64 lastClass{ ~u64{} };

        for ( const auto &[key, index]: order ) {
            const auto sizeClass{ key >> kSizeShift };

            if ( sizeClass != lastClass || mPartitions.back().mCount == kGeometryPartitionSize ) {
                Open();
                lastClass = sizeClass;
            }

            const auto number{ static_cast<u32>( mPartitions.size() ) - 1 };
            const auto place{ number * kGeometryPartitionSize + mPartitions[number].mCount++ };
            mSlots[place] = slots[index];
            mPlaces[slots[index]] = place;
        }

        for ( u32 partition{}; partition < mPartitions.size(); ++partition ) {
            Measure( partition, bounds );
            mSizes[partition] = GetSize( mPartitions[partition] );
        }

        mDisorder = 0;
        mUpdatesSinceSort = 0;
        UploadAll();
    }

    auto InstancePartitions::UploadAll() -> void {
        for ( u32 partition{}; partition < mPartitions.size(); ++partition ) {
            MarkBox( partition );
            MarkSlots( partition );
        }
    }

    auto InstancePartitions::Upload( TransferContext &context, const FGBufferHandle partitions, const FGBufferHandle slots ) -> void {
        for ( const auto partition: mChangedBoxes ) {
            mMarks[partition] = 0;
        }

        for ( const auto partition: mChangedSlots ) {
            mMarks[partition] = 0;
        }

        // How many a partition holds stands beside its box.
        TakeRuns( mChangedBoxes, [&]( const usize first, const usize count ) {
            context.Upload( partitions, first * sizeof( GeometryInstancePartition ), mPartitions.data() + first, count * sizeof( GeometryInstancePartition ) );
        } );

        constexpr usize kSlotsBytes{ kGeometryPartitionSize * sizeof( u32 ) };
        TakeRuns( mChangedSlots, [&]( const usize first, const usize count ) {
            context.Upload( slots, first * kSlotsBytes, mSlots.data() + first * kGeometryPartitionSize, count * kSlotsBytes );
        } );
    }

    // =================================================
    // Culling of those places
    // =================================================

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
        mPipeline = graph.CreateCompute( string::Format( "{}_PartitionsPipeline", mName ), "GeometryPartitions_Comp.slang" );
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
                context.Dispatch( DivideUp( mPartitionCount, kGeometryCullGroupSize ), mViewCount, 1 );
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

    // =================================================
    // Culling of clusters
    // =================================================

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
            return graph.CreateCompute( string::Format( "{}_{}Pipeline", mName, name ), shader );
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
                .Executes( [this, phase]( ComputeContext &context ) {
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
            .Executes( [this, phase]( ComputeContext &context ) {
                if ( mViews.empty() ) {
                    return;
                }

                if ( phase == VirtualPhase::eSecond ) {
                    Dispatch( context, mLaterPipeline, phase, 0, { DivideUp( mCapacities.mLater, kThreads ), 1, 1 } );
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
            .Executes( [this]( TransferContext &context ) {
                context.CopyBuffer( mHeads, mHeadsReadback );
                context.CopyBuffer( mDraws, mDrawsReadback );
                context.CopyBuffer( mWanted, mWantedReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &, const FGResources &manager ) {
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
            const auto words{ DivideUp( mGroupCount, kWordBits ) };
            const auto heads{ kDrawLists + GetListsPerView() * GetPhaseCount() * static_cast<u32>( mViews.size() ) };
            Dispatch( context, mResetPipeline, phase, 0, { DivideUp( eastl::max( words, eastl::max( heads, kHeadCount ) ), kThreads ), 1, 1 } );
            context.WaitForBufferWrites();
            context.Bind( mInstancePipeline );
            context.SetParameters( VirtualCullParameters{ .mFrame = context.GetAddress( mFrame ), .mPhase = static_cast<u32>( phase ) } );
            mPartitions.Dispatch( context );
            context.WaitForBufferWrites();
        }

        // One more for those that are tested again: they start with themselves instead of their children.
        for ( u32 round{}; round < eastl::min( mWorld->mClusters.GetDepth() + 1, kRounds ); ++round ) {
            Dispatch( context, mNodePipeline, phase, round, { DivideUp( mCapacities.mNodes, kThreads ), 1, 1 } );
            context.WaitForBufferWrites();
        }
    }

    auto VirtualCulling::ReadBack( const FGResources &manager ) -> void {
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
        mWorld->mClusters.Request( { wanted, DivideUp( eastl::min( mGroupCount, kVirtualMaxWorldGroups ), kWordBits ) } );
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

}// namespace mikoto::graphics
