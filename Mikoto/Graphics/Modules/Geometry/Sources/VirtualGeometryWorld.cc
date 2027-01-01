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
#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Modules/Geometry/GeometryArena.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/VirtualGeometryWorld.hh>

#include <Logging/Logger.hh>

#include <Memory/Allocator.hh>
#include <Memory/HeapAllocator.hh>

#include <Threading/TaskService.hh>

namespace mikoto::graphics {

    using namespace core;

    // =================================================
    // Ranges of a buffer
    // =================================================

    auto RangeAllocator::Reset( const u32 capacity ) -> void {
        mFree.clear();
        mCapacity = 0;
        mUsed = 0;
        Grow( capacity );
    }

    auto RangeAllocator::Grow( const u32 capacity ) -> void {
        if ( capacity <= mCapacity ) {
            return;
        }

        const auto first{ mCapacity };
        const auto count{ capacity - mCapacity };
        mCapacity = capacity;
        mUsed += count;
        Free( first, count );
    }

    auto RangeAllocator::Allocate( const u32 count ) -> eastl::optional<u32> {
        const auto range{ eastl::find_if( mFree.begin(), mFree.end(), [count]( const Range &free ) { return free.mCount >= count; } ) };

        if ( range == mFree.end() ) {
            return {};
        }

        const auto first{ range->mFirst };
        range->mFirst += count;
        range->mCount -= count;
        mUsed += count;

        if ( range->mCount == 0 ) {
            mFree.erase( range );
        }

        return first;
    }

    auto RangeAllocator::AllocateGrowing( const u32 count, const u32 limit ) -> eastl::optional<u32> {
        if ( const auto first{ Allocate( count ) } ) {
            return first;
        }

        Grow( static_cast<u32>( eastl::min<u64>( eastl::max( u64{ mCapacity } * 2, u64{ mCapacity } + count ), limit ) ) );
        return Allocate( count );
    }

    auto RangeAllocator::Free( const u32 first, const u32 count ) -> void {
        if ( count == 0 ) {
            return;
        }

        mUsed -= count;
        auto next{ eastl::lower_bound( mFree.begin(), mFree.end(), first, []( const Range &range, const u32 place ) { return range.mFirst < place; } ) };
        const bool joinsNext{ next != mFree.end() && first + count == next->mFirst };
        const bool joinsLast{ next != mFree.begin() && eastl::prev( next )->mFirst + eastl::prev( next )->mCount == first };

        if ( joinsLast && joinsNext ) {
            eastl::prev( next )->mCount += count + next->mCount;
            mFree.erase( next );
        }
        else if ( joinsLast ) {
            eastl::prev( next )->mCount += count;
        }
        else if ( joinsNext ) {
            next->mFirst = first;
            next->mCount += count;
        }
        else {
            mFree.insert( next, Range{ .mFirst = first, .mCount = count } );
        }
    }

    // =================================================
    // The meshes of a world
    // =================================================

    static constexpr u32 kWordBits{ 32 };

    // The pool grows in steps, since growing empties it.
    static constexpr usize kPoolStep{ 32 * 1024 * 1024 };

    // Bytes being read at once, and groups one worker reads in a row.
    static constexpr usize kMaximumLoadingBytes{ 64 * 1024 * 1024 };
    static constexpr usize kReadBatch{ 16 };

    // Frames that a group stays after the last view asked for it, and that a pool stays after the last view that draws clusters.
    static constexpr u64 kGroupPatience{ 60 };
    static constexpr u64 kPoolPatience{ 600 };

    // With too little memory everything gets coarser, frame by frame, and slowly finer again once there is room.
    static constexpr f32 kCoarsening{ 1.05f };
    static constexpr f32 kRefining{ 1.01f };
    static constexpr f32 kCoarsest{ 16.0f };
    static constexpr f32 kRoomyShare{ 0.85f };

    // Frames between two looks at how much of the pool is in use.
    static constexpr u64 kCountInterval{ 16 };

    static auto GetStorageDescription( const eastl::string_view name ) -> rhi::BufferCreateDescription {
        return rhi::BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( 65'536 )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetCpuAccessType( rhi::AccessType::eRead );
    }

    // Whom identities belong to stands behind the parts, in rows of the same size.
    MKT_NODISCARD static auto GetOwnerRows( const VirtualMesh &mesh ) -> u32 {
        return static_cast<u32>( ( mesh.GetTables().mOwners.size() * sizeof( u32 ) + sizeof( VirtualPart ) - 1 ) / sizeof( VirtualPart ) );
    }

    MKT_NODISCARD static auto GetPartRows( const VirtualMesh &mesh ) -> u32 {
        return static_cast<u32>( mesh.GetTables().mParts.size() ) + GetOwnerRows( mesh );
    }

    static auto CountClusters( const eastl::vector<ubyte> &page, const u32 count ) -> eastl::vector<VirtualClusterCounts> {
        constexpr u32 kCountMask{ 0xFF };// VirtualCluster::mLayout
        eastl::vector<VirtualClusterCounts> counts( count );

        for ( u32 index{}; index < count; ++index ) {
            VirtualCluster cluster{};
            std::memcpy( &cluster, page.data() + index * sizeof( VirtualCluster ), sizeof( cluster ) );
            counts[index] = {
                .mFinerGroup = cluster.mFinerGroup,
                .mVertices = static_cast<u16>( cluster.mLayout & kCountMask ),
                .mTriangles = static_cast<u16>( cluster.mLayout >> 8 & kCountMask ),
            };
        }

        return counts;
    }

    VirtualGeometryWorld::VirtualGeometryWorld() {
        mMeshStorage->mDescription = GetStorageDescription( "VirtualMeshes" );
        mNodeStorage->mDescription = GetStorageDescription( "VirtualNodes" );
        mGroupStorage->mDescription = GetStorageDescription( "VirtualGroups" );
        mPageStorage->mDescription = GetStorageDescription( "VirtualPages" );
        mPartStorage->mDescription = GetStorageDescription( "VirtualParts" );
    }

    auto VirtualGeometryWorld::KeepAlive() -> void {
        mLastUse = mFrame + 1;
    }

    auto VirtualGeometryWorld::SetMemoryShare( const f32 share ) -> void {
        mAllowedShare = eastl::max( mAllowedShare, share );
    }

    auto VirtualGeometryWorld::GetRevision() const -> u64 {
        return mRevision;
    }

    auto VirtualGeometryWorld::GetGroupCapacity() const -> u32 {
        return mGroupRanges.GetCapacity();
    }

    auto VirtualGeometryWorld::HasMeshes() const -> bool {
        return mFreeMeshes.size() != mMeshes.size();
    }

    auto VirtualGeometryWorld::GetDepth() const -> u32 {
        u32 depth{};

        for ( const auto &mesh: mMeshes ) {
            depth = eastl::max( depth, mesh.mSource ? mesh.mSource->GetDescription().mDepth : 0u );
        }

        return depth;
    }

    auto VirtualGeometryWorld::GetErrorScale() const -> f32 {
        return mErrorScale;
    }

    auto VirtualGeometryWorld::GetStatistics() const -> VirtualGeometryStatistics {
        VirtualGeometryStatistics statistics{
            .mMeshes = static_cast<u32>( mMeshes.size() - mFreeMeshes.size() ),
            .mGroups = mGroupRanges.GetUsed(),
            .mPoolBytes = usize{ mPool.GetCapacity() } * kVirtualPageAlignment,
            .mUsedBytes = usize{ mPool.GetUsed() } * kVirtualPageAlignment,
            .mErrorScale = mErrorScale,
        };

        for ( const auto &mesh: mMeshes ) {
            if ( mesh.mSource ) {
                statistics.mClusters += mesh.mSource->GetDescription().mClusterCount;
                statistics.mTotalBytes += mesh.mSource->GetSource().mBytes;
            }
        }

        for ( const auto &group: mGroups ) {
            statistics.mResidentGroups += group.mState == GroupState::eResident ? 1u : 0u;
            statistics.mLoadingGroups += group.mState == GroupState::eLoading || group.mState == GroupState::eLoaded ? 1u : 0u;
        }

        return statistics;
    }

    auto VirtualGeometryWorld::Request( const eastl::span<const u32> groups ) -> void {
        const auto words{ eastl::min<usize>( groups.size(), mGroups.size() / kWordBits ) };

        for ( usize word{}; word < words; ++word ) {
            for ( auto bits{ groups[word] }; bits != 0; bits &= bits - 1 ) {
                const auto index{ static_cast<u32>( word * kWordBits + std::countr_zero( bits ) ) };
                auto &group{ mGroups[index] };

                // Tables may have changed since the view drew: a freed row has no pages to load.
                if ( group.mCount == 0 ) {
                    continue;
                }

                if ( group.mState == GroupState::eAbsent && group.mLastWanted != mFrame ) {
                    mRequests.push_back( index );
                }

                group.mLastWanted = mFrame;
            }
        }
    }

    auto VirtualGeometryWorld::RequestDetail( const u32 mesh, const f32 error ) -> void {
        if ( mesh >= mMeshes.size() || !mMeshes[mesh].mSource ) {
            return;
        }

        auto &wanted{ mMeshes[mesh] };
        wanted.mAllowedError = error;
        wanted.mLastDetail = mFrame;

        for ( u32 local{}; local < wanted.mSource->GetGroups().size(); ++local ) {
            const auto index{ wanted.mFirstGroup + local };
            auto &group{ mGroups[index] };

            // Where a simpler version would be off by more, the group itself has to be there.
            if ( mGroupRows[index].mError <= error * mErrorScale ) {
                continue;
            }

            if ( group.mState == GroupState::eAbsent && group.mLastWanted != mFrame ) {
                mRequests.push_back( index );
            }

            group.mLastWanted = mFrame;
        }
    }

    auto VirtualGeometryWorld::GetMeshCount() const -> u32 {
        return static_cast<u32>( mMeshes.size() );
    }

    auto VirtualGeometryWorld::GetMesh( const u32 mesh ) const -> const VirtualMeshHandle & {
        return mMeshes[mesh].mSource;
    }

    auto VirtualGeometryWorld::GetMeshRevision( const u32 mesh ) const -> u64 {
        return mesh < mMeshes.size() ? mMeshes[mesh].mRevision : 0;
    }

    auto VirtualGeometryWorld::GetMeshSerial( const u32 mesh ) const -> u64 {
        return mesh < mMeshes.size() ? mMeshes[mesh].mSerial : 0;
    }

    auto VirtualGeometryWorld::GetClusters( const u32 mesh, const u32 group ) const -> eastl::span<const VirtualClusterCounts> {
        const auto &found{ mGroups[mMeshes[mesh].mFirstGroup + group] };
        return found.mState == GroupState::eResident ? eastl::span<const VirtualClusterCounts>{ found.mClusters } : eastl::span<const VirtualClusterCounts>{};
    }

    auto VirtualGeometryWorld::Clear() -> void {
        mMeshes.clear();
        mFreeMeshes.clear();
        mRecords.clear();
        mGroupRows.clear();
        mGroups.clear();
        mNodeRanges.Reset( 0 );
        mGroupRanges.Reset( 0 );
        mPartRanges.Reset( 0 );
        mPool.Reset( mPool.GetCapacity() );
        mResident.clear();
        mRequests.clear();
        mUnused.clear();
        mLoaded.clear();
        mPages.clear();
        mDirtyMeshes.clear();
        mDirtyGroups.clear();
        mArenaRevision = ~u64{};
        mErrorScale = 1.0f;
        ++mRevision;
    }

    // ------------------------------------------------------------------------------------
    // Meshes
    // ------------------------------------------------------------------------------------

    auto VirtualGeometryWorld::AddMesh( const VirtualMeshHandle &source, const u32 arenaSlot ) -> void {
        const auto nodes{ source->GetNodes() };
        const auto groups{ source->GetGroups() };
        const auto &description{ source->GetDescription() };

        // Whole words of the views' bits. Without room for more, a mesh keeps its levels of detail.
        const auto firstGroup{ mGroupRanges.AllocateGrowing( static_cast<u32>( groups.size() + kWordBits - 1 ) / kWordBits * kWordBits, kVirtualMaxWorldGroups ) };
        const auto firstNode{ mNodeRanges.AllocateGrowing( static_cast<u32>( nodes.size() ) ) };
        const auto firstPart{ source->HasParts() ? mPartRanges.AllocateGrowing( GetPartRows( *source ) ) : eastl::optional<u32>{ 0 } };

        if ( !firstGroup || !firstNode || !firstPart ) {
            MKT_CORE_LOGGER_WARN( "The world has too many virtual meshes: one is drawn with its levels of detail instead." );
            return;
        }

        u32 index{};

        if ( mFreeMeshes.empty() ) {
            index = static_cast<u32>( mMeshes.size() );
            mMeshes.emplace_back();
            mRecords.emplace_back();
        }
        else {
            index = mFreeMeshes.back();
            mFreeMeshes.pop_back();
        }

        auto &mesh{ mMeshes[index] };
        mesh = Mesh{
            .mSource = source,
            .mArenaSlot = arenaSlot,
            .mFirstNode = *firstNode,
            .mFirstGroup = *firstGroup,
            .mFirstPart = *firstPart,
            .mSerial = ++mSerial,
            .mRevision = mSerial,
        };

        mGroupRows.resize( mGroupRanges.GetCapacity() );
        mGroups.resize( mGroupRanges.GetCapacity() );

        for ( u32 local{}; local < groups.size(); ++local ) {
            const auto global{ mesh.mFirstGroup + local };
            const bool isSimplest{ source->GetCoarser( local ).empty() };
            mGroupRows[global] = groups[local];
            mGroupRows[global].mPage = kVirtualNoIndex;
            mGroups[global] = Group{
                .mMesh = index,
                .mCount = source->GetPageBytes( local ) / kVirtualPageAlignment,
                .mIsPinned = isSimplest,
            };
            mDirtyGroups.push_back( global );
            mesh.mMissingPins += isSimplest ? 1u : 0u;
        }

        mRecords[index] = VirtualMeshRecord{
            .mGridOrigin = description.mGridOrigin,
            .mGridStep = description.mGridStep,
            .mFirstNode = mesh.mFirstNode,
            .mRootCount = description.mRootCount,
            .mFirstGroup = mesh.mFirstGroup,
            .mFlags = description.mFlags,
            .mFirstPart = mesh.mFirstPart,
            .mFirstOwner = mesh.mFirstPart + static_cast<u32>( source->GetTables().mParts.size() ),
            .mPartIdentities = description.mPartIdentities,
            .mBlockGroups = description.mBlockGroups,
        };
        mDirtyMeshes.push_back( index );
    }

    auto VirtualGeometryWorld::RemoveMesh( const u32 index ) -> void {
        auto &mesh{ mMeshes[index] };
        const auto groups{ static_cast<u32>( mesh.mSource->GetGroups().size() ) };

        for ( u32 local{}; local < groups; ++local ) {
            auto &group{ mGroups[mesh.mFirstGroup + local] };

            if ( group.mState != GroupState::eAbsent ) {
                mPool.Free( group.mFirst, group.mCount );
                Forget( group );
            }

            group = {};
            mGroupRows[mesh.mFirstGroup + local].mPage = kVirtualNoIndex;
        }

        mNodeRanges.Free( mesh.mFirstNode, static_cast<u32>( mesh.mSource->GetNodes().size() ) );
        mGroupRanges.Free( mesh.mFirstGroup, ( groups + kWordBits - 1 ) / kWordBits * kWordBits );

        if ( mesh.mSource->HasParts() ) {
            mPartRanges.Free( mesh.mFirstPart, GetPartRows( *mesh.mSource ) );
        }

        mesh = {};
        mFreeMeshes.push_back( index );
        ++mRevision;
    }

    auto VirtualGeometryWorld::FollowMeshes( GeometryArena &arena ) -> void {
        const auto findSource{ [&arena]( const u32 slot ) -> VirtualMeshHandle {
            const auto data{ slot < arena.GetSlotCount() ? arena.GetFullMesh( slot ) : MeshRenderDataHandle{} };
            return data ? data->GetVirtualMesh() : VirtualMeshHandle{};
        } };

        // A mesh whose vertices were changed has no clusters any more.
        for ( u32 index{}; index < mMeshes.size(); ++index ) {
            const auto &mesh{ mMeshes[index] };

            if ( mesh.mSource && findSource( mesh.mArenaSlot ) != mesh.mSource ) {
                if ( mesh.mArenaSlot < arena.GetSlotCount() && arena.GetVirtualMesh( mesh.mArenaSlot ) == index + 1 ) {
                    arena.SetVirtualMesh( mesh.mArenaSlot, 0 );
                }

                RemoveMesh( index );
            }
        }

        if ( mArenaRevision == arena.GetLayoutRevision() ) {
            return;
        }

        mArenaRevision = arena.GetLayoutRevision();
        eastl::vector<ubyte> isKnown( arena.GetSlotCount(), 0 );

        for ( const auto &mesh: mMeshes ) {
            if ( mesh.mSource ) {
                isKnown[mesh.mArenaSlot] = 1;
            }
        }

        for ( u32 slot{}; slot < isKnown.size(); ++slot ) {
            if ( const auto source{ findSource( slot ) }; source && isKnown[slot] == 0 ) {
                AddMesh( source, slot );
            }
        }
    }

    auto VirtualGeometryWorld::ResizePool( FGResourcePreparationContext &context, const GeometrySceneInfo &info, GeometryArena &arena ) -> void {
        usize total{};

        for ( const auto &mesh: mMeshes ) {
            total += mesh.mSource ? mesh.mSource->GetSource().mBytes : 0;
        }

        const auto memory{ static_cast<f64>( RenderSystem::Get()->GetGpuDevice()->GetMemoryTotal() ) * mMemoryShare };
        const auto budget{ eastl::max( static_cast<usize>( memory ) / kPoolStep, usize{ 1 } ) * kPoolStep };
        const auto wanted{ eastl::min( ( total + kPoolStep - 1 ) / kPoolStep * kPoolStep, budget ) };
        const auto capacity{ usize{ mPool.GetCapacity() } * kVirtualPageAlignment };

        if ( wanted <= capacity && capacity <= budget ) {
            return;
        }

        context.ReplaceBufferStorage( info.mVirtualPageBuffer, wanted );
        mPool.Reset( static_cast<u32>( wanted / kVirtualPageAlignment ) );
        mPages.clear();
        mLoaded.clear();
        mRequests.clear();
        mResident.clear();

        for ( u32 index{}; index < mMeshes.size(); ++index ) {
            auto &mesh{ mMeshes[index] };

            if ( !mesh.mSource ) {
                continue;
            }

            mesh.mSerial = ++mSerial;
            mesh.mRevision = mSerial;
            mesh.mMissingPins = 0;
            arena.SetVirtualMesh( mesh.mArenaSlot, 0 );

            for ( u32 local{}; local < mesh.mSource->GetGroups().size(); ++local ) {
                auto &group{ mGroups[mesh.mFirstGroup + local] };
                group.mState = GroupState::eAbsent;
                group.mClusters.clear();
                group.mUsers = 0;
                mesh.mMissingPins += group.mIsPinned ? 1u : 0u;

                if ( auto &row{ mGroupRows[mesh.mFirstGroup + local] }; row.mPage != kVirtualNoIndex ) {
                    row.mPage = kVirtualNoIndex;
                    mDirtyGroups.push_back( mesh.mFirstGroup + local );
                }
            }
        }

        ++mRevision;
    }

    // ------------------------------------------------------------------------------------
    // Pages
    // ------------------------------------------------------------------------------------

    auto VirtualGeometryWorld::CanPublish( const u32 index ) const -> bool {
        const auto &mesh{ mMeshes[mGroups[index].mMesh] };
        const auto coarser{ mesh.mSource->GetCoarser( index - mesh.mFirstGroup ) };
        return eastl::all_of( coarser.begin(), coarser.end(), [&]( const u32 local ) { return mGroups[mesh.mFirstGroup + local].mState == GroupState::eResident; } );
    }

    auto VirtualGeometryWorld::Publish( const u32 index, GeometryArena &arena ) -> void {
        auto &group{ mGroups[index] };
        auto &mesh{ mMeshes[group.mMesh] };
        group.mState = GroupState::eResident;
        group.mPlace = static_cast<u32>( mResident.size() );
        mResident.push_back( index );
        mGroupRows[index].mPage = group.mFirst;
        mDirtyGroups.push_back( index );
        mesh.mRevision = ++mSerial;
        ++mRevision;

        if ( group.mIsPinned && --mesh.mMissingPins == 0 ) {
            arena.SetVirtualMesh( mesh.mArenaSlot, group.mMesh + 1 );
        }
    }

    auto VirtualGeometryWorld::Forget( Group &group ) -> void {
        if ( group.mState != GroupState::eResident ) {
            return;
        }

        // The last one takes its place.
        const auto last{ mResident.back() };
        mResident[group.mPlace] = last;
        mGroups[last].mPlace = group.mPlace;
        mResident.pop_back();
    }

    auto VirtualGeometryWorld::Release( const u32 index ) -> void {
        auto &group{ mGroups[index] };
        auto &mesh{ mMeshes[group.mMesh] };
        mPool.Free( group.mFirst, group.mCount );
        Forget( group );
        group.mState = GroupState::eAbsent;
        group.mClusters.clear();
        mesh.mRevision = ++mSerial;

        for ( const auto local: mesh.mSource->GetCoarser( index - mesh.mFirstGroup ) ) {
            --mGroups[mesh.mFirstGroup + local].mUsers;
        }

        if ( auto &row{ mGroupRows[index] }; row.mPage != kVirtualNoIndex ) {
            row.mPage = kVirtualNoIndex;
            mDirtyGroups.push_back( index );
            ++mRevision;
        }
    }

    auto VirtualGeometryWorld::TakeArrivals( GeometryArena &arena ) -> void {
        eastl::vector<Arrival> arrivals{};

        {
            const std::scoped_lock lock{ mInbox->mMutex };
            arrivals.swap( mInbox->mArrivals );
        }

        for ( auto &arrival: arrivals ) {
            mLoadingBytes -= arrival.mBytes.size();

            if ( arrival.mMesh >= mMeshes.size() || mMeshes[arrival.mMesh].mSerial != arrival.mSerial ) {
                continue;
            }

            auto &group{ mGroups[arrival.mGroup] };
            group.mState = GroupState::eLoaded;
            group.mClusters = CountClusters( arrival.mBytes, mGroupRows[arrival.mGroup].mClusterCount );
            mLoaded.push_back( arrival.mGroup );
            mPages.push_back( eastl::move( arrival ) );
        }

        // Simpler ones first, so that a group that came with its simpler versions need not wait. What still has to is
        // uploaded all the same: its row says when it counts.
        eastl::sort( mLoaded.begin(), mLoaded.end(), [&]( const u32 left, const u32 right ) { return mGroupRows[left].mLevel > mGroupRows[right].mLevel; } );
        eastl::vector<u32> waiting{};

        for ( const auto index: mLoaded ) {
            if ( mGroups[index].mState != GroupState::eLoaded ) {
                continue;
            }

            if ( CanPublish( index ) ) {
                Publish( index, arena );
            }
            else {
                waiting.push_back( index );
            }
        }

        mLoaded = eastl::move( waiting );
    }

    auto VirtualGeometryWorld::IsUnused( const Group &group ) const -> bool {
        return !group.mIsPinned && group.mUsers == 0 && group.mLastWanted + kGroupPatience < mFrame;
    }

    auto VirtualGeometryWorld::CountUsed() const -> usize {
        usize used{};

        for ( const auto index: mResident ) {
            used += IsUnused( mGroups[index] ) ? 0 : mGroups[index].mCount;
        }

        return used;
    }

    auto VirtualGeometryWorld::GetUrgency( const u32 group ) const -> f32 {
        const auto &mesh{ mMeshes[mGroups[group].mMesh] };
        return mesh.mAllowedError > 0.0f && mesh.mLastDetail + kGroupPatience >= mFrame ? mGroupRows[group].mError / mesh.mAllowedError : 0.0f;
    }

    auto VirtualGeometryWorld::MakeRoom( const u32 count ) -> eastl::optional<u32> {
        auto first{ mPool.Allocate( count ) };

        if ( !first && !mIsUnusedKnown ) {
            mIsUnusedKnown = true;
            mUnused.clear();

            for ( const auto index: mResident ) {
                if ( IsUnused( mGroups[index] ) ) {
                    mUnused.push_back( index );
                }
            }

            eastl::sort( mUnused.begin(), mUnused.end(), [&]( const u32 left, const u32 right ) { return mGroups[left].mLastWanted > mGroups[right].mLastWanted; } );
        }

        while ( !first && !mUnused.empty() ) {
            const auto index{ mUnused.back() };
            mUnused.pop_back();

            // A group being loaded right now may build on it.
            if ( mGroups[index].mUsers == 0 && mGroups[index].mLastWanted != mFrame ) {
                Release( index );
                first = mPool.Allocate( count );
            }
        }

        return first;
    }

    auto VirtualGeometryWorld::LoadGroup( const u32 index ) -> bool {
        const auto &mesh{ mMeshes[mGroups[index].mMesh] };
        const auto coarser{ mesh.mSource->GetCoarser( index - mesh.mFirstGroup ) };

        for ( const auto local: coarser ) {
            auto &group{ mGroups[mesh.mFirstGroup + local] };
            group.mLastWanted = mFrame;

            if ( group.mState == GroupState::eAbsent && !LoadGroup( mesh.mFirstGroup + local ) ) {
                return false;
            }
        }

        auto &group{ mGroups[index] };
        const auto first{ MakeRoom( group.mCount ) };

        if ( !first ) {
            return false;
        }

        for ( const auto local: coarser ) {
            ++mGroups[mesh.mFirstGroup + local].mUsers;
        }

        group.mFirst = *first;
        group.mState = GroupState::eLoading;
        mLoadingBytes += usize{ group.mCount } * kVirtualPageAlignment;
        mLoads.push_back( index );
        return true;
    }

    auto VirtualGeometryWorld::Load() -> void {
        mLoads.clear();
        mIsUnusedKnown = false;

        // What meshes need to be drawn at all comes before what views ask for, then what would show most, and simple before fine.
        for ( const auto &mesh: mMeshes ) {
            for ( u32 local{}; mesh.mMissingPins != 0 && local < mesh.mSource->GetGroups().size(); ++local ) {
                if ( const auto &group{ mGroups[mesh.mFirstGroup + local] }; group.mIsPinned && group.mState == GroupState::eAbsent ) {
                    mRequests.push_back( mesh.mFirstGroup + local );
                }
            }
        }

        eastl::sort( mRequests.begin(), mRequests.end(), [&]( const u32 left, const u32 right ) {
            const auto &a{ mGroups[left] };
            const auto &b{ mGroups[right] };

            if ( a.mIsPinned != b.mIsPinned ) {
                return a.mIsPinned;
            }

            const auto first{ GetUrgency( left ) };
            const auto second{ GetUrgency( right ) };
            return first != second ? first > second : mGroupRows[left].mLevel > mGroupRows[right].mLevel;
        } );

        for ( const auto index: mRequests ) {
            if ( mLoadingBytes >= kMaximumLoadingBytes ) {
                break;
            }

            if ( mGroups[index].mCount != 0 && mGroups[index].mState == GroupState::eAbsent && !LoadGroup( index ) ) {
                mLastShortage = mFrame;
                break;
            }
        }

        // Whoever still needs the rest asks again.
        mRequests.clear();

        // Groups stay until someone needs their room, so a full pool says nothing.
        if ( mErrorScale > 1.0f && mFrame % kCountInterval == 0 ) {
            mUsedPages = CountUsed();
        }

        if ( mLastShortage == mFrame ) {
            mErrorScale = eastl::min( mErrorScale * kCoarsening, kCoarsest );
            mUsedPages = mPool.GetUsed();
        }
        else if ( mLastShortage + kGroupPatience < mFrame && static_cast<f32>( mUsedPages ) < static_cast<f32>( mPool.GetCapacity() ) * kRoomyShare ) {
            mErrorScale = eastl::max( mErrorScale / kRefining, 1.0f );
        }

        struct Read {
            VirtualMeshHandle mSource{};
            u32 mLocal{};
            Arrival mArrival{};
        };

        for ( usize first{}; first < mLoads.size(); first += kReadBatch ) {
            eastl::vector<Read> reads{};

            for ( usize place{ first }; place < eastl::min( first + kReadBatch, mLoads.size() ); ++place ) {
                const auto index{ mLoads[place] };
                const auto &group{ mGroups[index] };
                const auto &mesh{ mMeshes[group.mMesh] };
                reads.push_back( Read{
                    .mSource = mesh.mSource,
                    .mLocal = index - mesh.mFirstGroup,
                    .mArrival = {
                        .mMesh = group.mMesh,
                        .mGroup = index,
                        .mSerial = mesh.mSerial,
                        .mBytes = eastl::vector<ubyte>( usize{ group.mCount } * kVirtualPageAlignment ),
                    },
                } );
            }

            threading::TaskService::Get()->ExecuteWorkerTask( [reads = eastl::move( reads ), inbox = mInbox]() mutable {
                MKT_PROFILE_NAMED( "VirtualGeometryRead" );

                // Files are read front to back where that is possible.
                eastl::sort( reads.begin(), reads.end(), []( const Read &left, const Read &right ) {
                    return left.mSource->GetSource().mOffset != right.mSource->GetSource().mOffset ? left.mSource->GetSource().mOffset < right.mSource->GetSource().mOffset : left.mLocal < right.mLocal;
                } );
                VirtualPageReader reader{};

                for ( auto &read: reads ) {
                    // Empty clusters: finer ones wait for this page, and asking for it every frame wouldn't help.
                    if ( !reader.Read( *read.mSource, read.mLocal, read.mArrival.mBytes ) ) {
                        MKT_CORE_LOGGER_WARN( "The clusters of a mesh could not be read: {}", read.mSource->GetSource().mFile );
                        eastl::fill( read.mArrival.mBytes.begin(), read.mArrival.mBytes.end(), ubyte{} );
                    }
                }

                const std::scoped_lock lock{ inbox->mMutex };

                for ( auto &read: reads ) {
                    inbox->mArrivals.push_back( eastl::move( read.mArrival ) );
                }
            } );
        }
    }

    auto VirtualGeometryWorld::Prepare( FGResourcePreparationContext &context, const GeometrySceneInfo &info, GeometryArena &arena ) -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Clusters" };

        ++mFrame;
        mMemoryShare = mAllowedShare > 0.0f ? mAllowedShare : mMemoryShare;
        mAllowedShare = 0.0f;

        if ( mLastUse == 0 || mLastUse + kPoolPatience < mFrame ) {
            if ( mPool.GetCapacity() != 0 ) {
                for ( const auto &mesh: mMeshes ) {
                    if ( mesh.mSource && mesh.mArenaSlot < arena.GetSlotCount() ) {
                        arena.SetVirtualMesh( mesh.mArenaSlot, 0 );
                    }
                }

                Clear();
                mPool.Reset( 0 );
                context.ReplaceBufferStorage( info.mVirtualPageBuffer, kVirtualPageAlignment );
            }

            return;
        }

        FollowMeshes( arena );
        ResizePool( context, info, arena );
        TakeArrivals( arena );
        Load();

        const auto markAll{ []( eastl::vector<u32> &dirty, const usize count ) {
            dirty.resize( count );

            for ( u32 index{}; index < count; ++index ) {
                dirty[index] = index;
            }
        } };

        if ( context.EnsureBufferCapacity( info.mVirtualMeshBuffer, eastl::max<usize>( mRecords.size(), 1 ) * sizeof( VirtualMeshRecord ) ) ) {
            markAll( mDirtyMeshes, mRecords.size() );
        }

        // The nodes and parts of a mesh go with its record.
        if ( context.EnsureBufferCapacity( info.mVirtualNodeBuffer, eastl::max<usize>( mNodeRanges.GetCapacity(), 1 ) * sizeof( VirtualNode ) ) ) {
            markAll( mDirtyMeshes, mRecords.size() );
        }

        if ( context.EnsureBufferCapacity( info.mVirtualPartBuffer, eastl::max<usize>( mPartRanges.GetCapacity(), 1 ) * sizeof( VirtualPart ) ) ) {
            markAll( mDirtyMeshes, mRecords.size() );
        }

        if ( context.EnsureBufferCapacity( info.mVirtualGroupBuffer, eastl::max<usize>( mGroupRows.size(), 1 ) * sizeof( VirtualGroup ) ) ) {
            markAll( mDirtyGroups, mGroupRows.size() );
        }
    }

    auto VirtualGeometryWorld::Upload( TransferContext &context, const GeometrySceneInfo &info ) -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Clusters" };

        for ( const auto &page: mPages ) {
            const auto &group{ mGroups[page.mGroup] };

            // It may have left again before anyone saw it.
            if ( group.mState == GroupState::eResident || group.mState == GroupState::eLoaded ) {
                context.Upload( info.mVirtualPageBuffer, usize{ group.mFirst } * kVirtualPageAlignment, page.mBytes.data(), page.mBytes.size() );
            }
        }

        for ( const auto index: mDirtyMeshes ) {
            const auto &mesh{ mMeshes[index] };

            if ( mesh.mSource ) {
                context.UploadValue( info.mVirtualMeshBuffer, usize{ index } * sizeof( VirtualMeshRecord ), mRecords[index] );
                context.UploadArray( info.mVirtualNodeBuffer, usize{ mesh.mFirstNode } * sizeof( VirtualNode ), mesh.mSource->GetNodes() );

                if ( mesh.mSource->HasParts() ) {
                    const auto &tables{ mesh.mSource->GetTables() };
                    context.UploadArray( info.mVirtualPartBuffer, usize{ mesh.mFirstPart } * sizeof( VirtualPart ), tables.mParts );
                    context.UploadArray( info.mVirtualPartBuffer, usize{ mRecords[index].mFirstOwner } * sizeof( VirtualPart ), tables.mOwners );
                }
            }
        }

        // Rows that lie side by side go together.
        eastl::sort( mDirtyGroups.begin(), mDirtyGroups.end() );
        mDirtyGroups.erase( eastl::unique( mDirtyGroups.begin(), mDirtyGroups.end() ), mDirtyGroups.end() );

        for ( usize first{}; first < mDirtyGroups.size(); ) {
            usize count{ 1 };

            while ( first + count < mDirtyGroups.size() && mDirtyGroups[first + count] == mDirtyGroups[first] + count ) {
                ++count;
            }

            context.Upload( info.mVirtualGroupBuffer, usize{ mDirtyGroups[first] } * sizeof( VirtualGroup ), mGroupRows.data() + mDirtyGroups[first], count * sizeof( VirtualGroup ) );
            first += count;
        }

        mPages.clear();
        mDirtyMeshes.clear();
        mDirtyGroups.clear();
    }

    // =================================================
    // The same for rays
    // =================================================

    // Clusters unpacked in a frame, to be built or measured, and how many measurements may be on their way.
    static constexpr usize kMostJobs{ 8192 };
    static constexpr usize kMostQuestions{ 4 };

    // What an unpacked cluster takes ( VirtualRayClusters_Comp.slang ): positions, then a byte per corner.
    static constexpr usize kCornerOffset{ kVirtualMaxVertices * sizeof( float3 ) };
    static constexpr usize kUnpackedBytes{ kCornerOffset + usize{ kVirtualMaxTriangles } * 3 };

    static constexpr usize kChunkBytes{ 16 * 1024 * 1024 };

    // How urgent a group is that a mesh can't be traced without.
    static constexpr f32 kNeeded{ eastl::numeric_limits<f32>::max() };

    // What counts for a mesh that no view has spoken for yet, in meters.
    static constexpr f32 kUnseenError{ 1.0f };

    // Groups are ranked in steps, this many until something is twice as urgent; the step in the middle is an urgency of 1.
    static constexpr f32 kStepsPerDouble{ 4.0f };
    static constexpr usize kUrgencySteps{ 160 };
    static constexpr f32 kMiddleStep{ 80.0f };

    // Groups fill this share of the memory at most: the rest is lost between them. What is there leaves only when it is
    // clearly less urgent than what waits, and smaller changes of any number than this share change no rank.
    static constexpr f64 kFilledShare{ 0.9 };
    static constexpr f32 kLeavingShare{ 0.5f };
    static constexpr f64 kNoticeable{ 0.1 };

    // Meshes that only get finer do so together, every so many frames: the whole scene is built again after each time. And
    // as many as have this many groups, since the processor goes through all of them.
    static constexpr u64 kRefineInterval{ 16 };
    static constexpr usize kMostRefinedGroups{ 131'072 };

    // Frames without a new cluster until a mesh counts as finished, and until everything is given back.
    static constexpr u64 kSettlePatience{ 2 * kRefineInterval };
    static constexpr u64 kPatience{ 600 };

    auto VirtualRayGeometry::IsSupported() -> bool {
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        const auto limits{ device->GetRayTracingLimits() };
        return device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::ClusterStructures ) && device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::ClusterStructures ) &&
               limits.mClusterVertices >= kVirtualMaxVertices && limits.mClusterTriangles >= kVirtualMaxTriangles;
    }

    auto VirtualRayGeometry::KeepAlive() -> void {
        mLastUse = mFrame + 1;
    }

    auto VirtualRayGeometry::WantDetail( const u32 mesh, const f32 error ) -> void {
        if ( mesh < mMeshes.size() && error > 0.0f ) {
            auto &wanted{ mMeshes[mesh].mWantedError };
            wanted = wanted > 0.0f ? eastl::min( wanted, error ) : error;
        }
    }

    auto VirtualRayGeometry::IsRefining() const -> bool {
        return mLastBuild != 0 && mLastBuild + kSettlePatience > mFrame;
    }

    auto VirtualRayGeometry::GetRevision() const -> u64 {
        return mRevision;
    }

    auto VirtualRayGeometry::GetMeshRevision() const -> u64 {
        return mMeshRevision;
    }

    auto VirtualRayGeometry::GetStructure( const u32 mesh, const u64 serial ) const -> rhi::AccelStructureHandle {
        return mesh < mMeshes.size() && mMeshes[mesh].mSerial == serial ? mMeshes[mesh].mStructure : rhi::AccelStructureHandle{};
    }

    auto VirtualRayGeometry::GetStatistics() const -> VirtualRayStatistics {
        VirtualRayStatistics statistics{};

        for ( const auto &mesh: mMeshes ) {
            statistics.mMeshes += mesh.mStructure ? 1u : 0u;

            for ( const auto &group: mesh.mGroups ) {
                statistics.mClusters += static_cast<u32>( group.mAddresses.size() );
            }
        }

        const auto unit{ usize{ RenderSystem::Get()->GetGpuDevice()->GetRayTracingLimits().mClusterAlignment } };

        for ( const auto &chunk: mChunks ) {
            statistics.mUsedBytes += chunk.mRanges.GetUsed() * unit;
            statistics.mCapacityBytes += GetChunkBytes( chunk );
        }

        return statistics;
    }

    auto VirtualRayGeometry::Clear() -> void {
        mMeshes.clear();
        mChunks.clear();
        mWaiting = {};
        mMeasured = {};
        mQuestions.clear();
        mPlan = {};
        mLeastUrgency = 0.0f;
        mIsRanked = false;
        ++mRevision;
        ++mMeshRevision;
    }

    // ------------------------------------------------------------------------------------
    // Memory
    // ------------------------------------------------------------------------------------

    auto VirtualRayGeometry::AddChunk( const u32 units, const bool isNeeded ) -> bool {
        auto *device{ RenderSystem::Get()->GetGpuDevice() };
        const usize alignment{ device->GetRayTracingLimits().mClusterAlignment };
        const auto bytes{ eastl::max( kChunkBytes, units * alignment ) };

        if ( !isNeeded && !RenderSystem::Get()->GetMemoryShares().CanTake( MemoryUser::eRayClusters, bytes ) ) {
            return false;
        }

        auto buffer{ device->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( "Ray-Tracing Clusters" )
            .SetByteSize( bytes + alignment )
            .SetResourceType( rhi::ResourceType::eRawBuffer_SRV )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::AccelStructureStorage ) ) };

        if ( !buffer ) {
            return false;
        }

        // A block that was given back leaves its place, since groups name theirs by number.
        auto free{ eastl::find_if( mChunks.begin(), mChunks.end(), []( const Chunk &chunk ) { return !chunk.mBuffer; } ) };

        if ( free == mChunks.end() ) {
            free = mChunks.insert( mChunks.end(), Chunk{} );
        }

        free->mAddress = memory::AlignUp( buffer->GetGpuDeviceAddress(), alignment );
        free->mBuffer = eastl::move( buffer );
        RenderSystem::Get()->GetMemoryShares().Take( MemoryUser::eRayClusters, bytes );
        free->mRanges.Reset( static_cast<u32>( bytes / alignment ) );
        return true;
    }

    auto VirtualRayGeometry::GetChunkBytes( const Chunk &chunk ) const -> usize {
        return usize{ chunk.mRanges.GetCapacity() } * RenderSystem::Get()->GetGpuDevice()->GetRayTracingLimits().mClusterAlignment;
    }

    auto VirtualRayGeometry::GiveBack() -> void {
        const auto &shares{ RenderSystem::Get()->GetMemoryShares() };
        const auto held{ shares.GetHeld( MemoryUser::eRayClusters ) };
        const auto limit{ shares.GetLimit( MemoryUser::eRayClusters ) };

        if ( held <= limit ) {
            return;
        }

        eastl::vector<ubyte> isLeaving( mChunks.size(), 0 );
        usize given{};

        for ( auto index{ mChunks.size() }; index-- > 0 && given < held - limit; ) {
            if ( const auto &chunk{ mChunks[index] }; chunk.mBuffer && chunk.mNeededGroups == 0 ) {
                isLeaving[index] = 1;
                given += GetChunkBytes( chunk );
            }
        }

        if ( given == 0 ) {
            return;
        }

        // The groups in them wait for room again.
        for ( auto &mesh: mMeshes ) {
            for ( const auto local: mesh.mPresent ) {
                if ( auto &group{ mesh.mGroups[local] }; group.mState == GroupState::eBuilt && group.mCount != 0 && isLeaving[group.mChunk] != 0 ) {
                    FreeGroup( group );
                    group.mState = GroupState::eMeasured;
                    mesh.mIsChanged = true;
                    mesh.mHasLost = true;
                }
            }
        }

        mIsRanked = false;
    }

    auto VirtualRayGeometry::PlaceGroup( Group &group, const bool isNeeded ) -> bool {
        const auto alignment{ RenderSystem::Get()->GetGpuDevice()->GetRayTracingLimits().mClusterAlignment };
        const auto units{ group.mUnits };

        if ( units == 0 ) {
            group.mAddresses.resize( group.mSizes.size(), 0 );
            return true;
        }

        // Once more with another block.
        for ( u32 attempt{}; attempt < 2; ++attempt ) {
            for ( u32 index{}; index < mChunks.size(); ++index ) {
                const auto first{ mChunks[index].mBuffer ? mChunks[index].mRanges.Allocate( units ) : eastl::optional<u32>{} };

                if ( !first ) {
                    continue;
                }

                group.mChunk = index;
                group.mFirst = *first;
                group.mCount = units;
                group.mIsNeeded = isNeeded;
                mChunks[index].mNeededGroups += isNeeded ? 1 : 0;
                auto address{ mChunks[index].mAddress + u64{ *first } * alignment };

                for ( const auto size: group.mSizes ) {
                    // One without triangles has no structure either.
                    group.mAddresses.push_back( size != 0 ? address : 0 );
                    address += memory::AlignUp( u64{ size }, u64{ alignment } );
                }

                return true;
            }

            if ( attempt == 0 && !AddChunk( units, isNeeded ) ) {
                break;
            }
        }

        return false;
    }

    auto VirtualRayGeometry::FreeGroup( Group &group ) -> void {
        if ( group.mState == GroupState::eBuilt && group.mCount != 0 ) {
            auto &chunk{ mChunks[group.mChunk] };
            chunk.mRanges.Free( group.mFirst, group.mCount );
            chunk.mNeededGroups -= group.mIsNeeded ? 1 : 0;

            // What is traced still keeps the memory until then.
            if ( chunk.mRanges.GetUsed() == 0 ) {
                chunk = {};
            }
        }

        group.mState = GroupState::eAbsent;
        group.mAddresses.clear();
        group.mCount = 0;
    }

    auto VirtualRayGeometry::FreeMesh( Mesh &mesh ) -> void {
        for ( auto &group: mesh.mGroups ) {
            FreeGroup( group );
        }

        mRevision += mesh.mStructure ? 1 : 0;
        mMeshRevision += mesh.mStructure ? 1 : 0;
        mesh = {};
    }

    // ------------------------------------------------------------------------------------
    // Following the clusters in memory
    // ------------------------------------------------------------------------------------

    auto VirtualRayGeometry::FollowMeshes( const VirtualGeometryWorld &world ) -> void {
        for ( auto index{ world.GetMeshCount() }; index < mMeshes.size(); ++index ) {
            FreeMesh( mMeshes[index] );
        }

        mMeshes.resize( world.GetMeshCount() );

        for ( u32 index{}; index < mMeshes.size(); ++index ) {
            auto &mesh{ mMeshes[index] };

            if ( mesh.mRevision == world.GetMeshRevision( index ) ) {
                continue;
            }

            // Structures of clusters can't be placed as parts are, so rays meet the ordinary version of such meshes.
            const auto &found{ world.GetMesh( index ) };
            const auto source{ found && !found->HasParts() ? found : VirtualMeshHandle{} };

            if ( mesh.mSource != source ) {
                FreeMesh( mesh );
                mesh.mSource = source;

                if ( source ) {
                    const auto groups{ source->GetGroups() };
                    mesh.mGroups.resize( groups.size() );
                    mesh.mOrder.resize( groups.size() );

                    for ( u32 group{}; group < groups.size(); ++group ) {
                        mesh.mOrder[group] = group;
                    }

                    eastl::sort( mesh.mOrder.begin(), mesh.mOrder.end(), [groups]( const u32 left, const u32 right ) { return groups[left].mLevel > groups[right].mLevel; } );
                }
            }

            mMeshRevision += mesh.mStructure && mesh.mSerial != world.GetMeshSerial( index ) ? 1 : 0;
            mesh.mSerial = world.GetMeshSerial( index );
            mesh.mRevision = world.GetMeshRevision( index );

            if ( source ) {
                FollowGroups( world, index );
            }
        }
    }

    auto VirtualRayGeometry::FollowGroups( const VirtualGeometryWorld &world, const u32 index ) -> void {
        auto &mesh{ mMeshes[index] };
        mesh.mPresent.clear();
        mIsRanked = false;

        // Simple before fine, so that a mesh can be traced as soon as possible.
        for ( const auto local: mesh.mOrder ) {
            auto &group{ mesh.mGroups[local] };
            const bool isResident{ !world.GetClusters( index, local ).empty() };

            if ( !isResident ) {
                mesh.mHasLost |= group.mState == GroupState::eBuilt;
                FreeGroup( group );
                continue;
            }

            mesh.mPresent.push_back( local );

            if ( group.mState == GroupState::eAbsent ) {
                const GroupName name{
                    .mMesh = index,
                    .mGroup = local,
                    .mSerial = mesh.mSerial,
                    .mUrgency = GetUrgency( mesh, local ),
                };
                Await( name, group.mSizes.empty() ? GroupState::eWaiting : GroupState::eMeasured );
            }
        }

        mesh.mIsChanged |= mesh.mHasLost;
    }

    // ------------------------------------------------------------------------------------
    // Who comes first
    // ------------------------------------------------------------------------------------

    MKT_NODISCARD static auto IsApart( const f64 left, const f64 right ) -> bool {
        return std::abs( left - right ) > kNoticeable * eastl::max( left, right );
    }

    MKT_NODISCARD static auto GetStep( const f32 urgency ) -> usize {
        const auto step{ std::floor( std::log2( urgency ) * kStepsPerDouble + kMiddleStep ) };
        return static_cast<usize>( eastl::clamp( step, 0.0f, static_cast<f32>( kUrgencySteps - 1 ) ) );
    }

    // The least that is on a step.
    MKT_NODISCARD static auto GetStepUrgency( const usize step ) -> f32 {
        return std::exp2( ( static_cast<f32>( step ) - kMiddleStep ) / kStepsPerDouble );
    }

    // A simpler version is off by more than what was made from it, so it always comes first.
    auto VirtualRayGeometry::GetUrgency( const Mesh &mesh, const u32 group ) const -> f32 {
        if ( mesh.mSource->GetCoarser( group ).empty() ) {
            return kNeeded;
        }

        return mesh.mSource->GetGroups()[group].mError / ( mesh.mAllowedError > 0.0f ? mesh.mAllowedError : kUnseenError );
    }

    auto VirtualRayGeometry::Await( const GroupName &name, const GroupState state ) -> void {
        mMeshes[name.mMesh].mGroups[name.mGroup].mState = state;

        if ( state == GroupState::eWaiting ) {
            mWaiting.push( name );
        }
        else if ( name.mUrgency >= mLeastUrgency ) {
            mMeasured.push( name );
        }
    }

    auto VirtualRayGeometry::Rank() -> void {
        MKT_BEGIN_PROFILER();

        const auto limit{ RenderSystem::Get()->GetMemoryShares().GetLimit( MemoryUser::eRayClusters ) };
        mIsRanked &= !IsApart( static_cast<f64>( limit ), static_cast<f64>( mRankedLimit ) );

        for ( auto &mesh: mMeshes ) {
            if ( mesh.mWantedError > 0.0f && IsApart( mesh.mWantedError, mesh.mAllowedError ) ) {
                mesh.mAllowedError = mesh.mWantedError;
                mIsRanked = false;
            }

            mesh.mWantedError = 0.0f;
        }

        if ( mIsRanked ) {
            return;
        }

        mIsRanked = true;
        mRankedLimit = limit;

        // From the most urgent step down, as far as there is room.
        eastl::array<usize, kUrgencySteps> steps{};
        usize taken{};

        for ( const auto &mesh: mMeshes ) {
            for ( const auto local: mesh.mPresent ) {
                const auto urgency{ GetUrgency( mesh, local ) };
                ( urgency == kNeeded ? taken : steps[GetStep( urgency )] ) += mesh.mGroups[local].mUnits;
            }
        }

        const auto unit{ RenderSystem::Get()->GetGpuDevice()->GetRayTracingLimits().mClusterAlignment };
        const auto room{ static_cast<usize>( static_cast<f64>( limit ) * kFilledShare ) / unit };
        auto step{ kUrgencySteps };

        while ( step != 0 && taken + steps[step - 1] <= room ) {
            taken += steps[--step];
        }

        mLeastUrgency = step != 0 ? GetStepUrgency( step ) : 0.0f;
        mWaiting = {};
        mMeasured = {};

        for ( u32 index{}; index < mMeshes.size(); ++index ) {
            auto &mesh{ mMeshes[index] };

            for ( const auto local: mesh.mPresent ) {
                auto &group{ mesh.mGroups[local] };
                const GroupName name{
                    .mMesh = index,
                    .mGroup = local,
                    .mSerial = mesh.mSerial,
                    .mUrgency = GetUrgency( mesh, local ),
                };

                if ( group.mState == GroupState::eBuilt && name.mUrgency < mLeastUrgency * kLeavingShare ) {
                    FreeGroup( group );
                    group.mState = GroupState::eMeasured;
                    mesh.mIsChanged = true;
                    mesh.mHasLost = true;
                }
                else if ( group.mState == GroupState::eWaiting || group.mState == GroupState::eMeasured ) {
                    Await( name, group.mState );
                }
            }
        }
    }

    auto VirtualRayGeometry::TakeAnswers() -> void {
        auto *device{ RenderSystem::Get()->GetGpuDevice() };
        const auto alignment{ device->GetRayTracingLimits().mClusterAlignment };

        for ( auto question{ mQuestions.begin() }; question != mQuestions.end(); ) {
            eastl::array<u64, 1> time{};

            if ( !question->mAnswered->Read( 0, time ) ) {
                ++question;
                continue;
            }

            const auto *sizes{ static_cast<const u32 *>( device->Map( question->mSizes.GetPtr() ) ) };

            for ( const auto &name: question->mGroups ) {
                // The mesh may be gone; the next answers lie behind its own all the same.
                if ( name.mMesh < mMeshes.size() && mMeshes[name.mMesh].mSerial == name.mSerial ) {
                    auto &group{ mMeshes[name.mMesh].mGroups[name.mGroup] };
                    group.mSizes.assign( sizes, sizes + name.mCount );
                    group.mUnits = 0;

                    for ( const auto size: group.mSizes ) {
                        group.mUnits += memory::AlignUp( size, alignment ) / alignment;
                    }

                    if ( group.mState == GroupState::eAsked ) {
                        Await( name, GroupState::eMeasured );
                        mIsRanked = false;
                    }
                }

                sizes += name.mCount;
            }

            device->UnMap( question->mSizes.GetPtr() );
            question = mQuestions.erase( question );
        }
    }

    // ------------------------------------------------------------------------------------
    // Planning a frame
    // ------------------------------------------------------------------------------------

    auto VirtualRayGeometry::AddJobs( const VirtualGeometryWorld &world, const GroupName &name ) -> void {
        const auto &group{ mMeshes[name.mMesh].mGroups[name.mGroup] };
        const auto clusters{ world.GetClusters( name.mMesh, name.mGroup ) };

        for ( u32 cluster{}; cluster < clusters.size(); ++cluster ) {
            mPlan.mJobs.push_back( Job{
                .mMesh = name.mMesh,
                .mGroup = name.mGroup,
                .mCluster = cluster,
            } );
            mPlan.mClusters.push_back( rhi::ClusterGeometry{
                .mID = GetVirtualTriangle( name.mGroup, cluster ),
                .mVertexCount = clusters[cluster].mVertices,
                .mTriangleCount = clusters[cluster].mTriangles,
                .mTarget = cluster < group.mAddresses.size() ? group.mAddresses[cluster] : 0,
            } );
        }
    }

    auto VirtualRayGeometry::PlanBuilds( const VirtualGeometryWorld &world ) -> void {
        // A name is out of date when its group left or its mesh did.
        const auto find{ [this]( const GroupName &name, const GroupState state ) -> Group * {
            if ( name.mMesh >= mMeshes.size() || mMeshes[name.mMesh].mSerial != name.mSerial ) {
                return nullptr;
            }

            auto &group{ mMeshes[name.mMesh].mGroups[name.mGroup] };
            return group.mState == state ? &group : nullptr;
        } };

        const auto hasRoom{ [this] {
            return mPlan.mJobs.size() + kVirtualMaxClusters <= kMostJobs;
        } };

        while ( !mMeasured.empty() && hasRoom() ) {
            const auto name{ mMeasured.top() };

            if ( auto *group{ find( name, GroupState::eMeasured ) } ) {
                if ( !PlaceGroup( *group, name.mUrgency == kNeeded ) ) {
                    break;
                }

                group->mState = GroupState::eBuilt;
                mMeshes[name.mMesh].mIsChanged = true;
                AddJobs( world, name );
            }

            mMeasured.pop();
        }

        mPlan.mBuildCount = mPlan.mJobs.size();
        mLastBuild = mPlan.mBuildCount != 0 ? mFrame : mLastBuild;

        while ( !mWaiting.empty() && hasRoom() && mQuestions.size() < kMostQuestions ) {
            auto name{ mWaiting.top() };
            mWaiting.pop();

            if ( auto *group{ find( name, GroupState::eWaiting ) } ) {
                const auto clusters{ world.GetClusters( name.mMesh, name.mGroup ) };
                name.mCount = static_cast<u32>( clusters.size() );

                // A page that couldn't be read has only empty clusters, which take nothing.
                if ( clusters.front().mTriangles == 0 ) {
                    group->mSizes.assign( name.mCount, 0u );
                    Await( name, GroupState::eMeasured );
                    continue;
                }

                group->mState = GroupState::eAsked;
                AddJobs( world, name );
                mPlan.mAsked.push_back( name );
            }
        }
    }

    auto VirtualRayGeometry::PlanMeshes( const VirtualGeometryWorld &world ) -> void {
        const auto count{ static_cast<u32>( mMeshes.size() ) };

        // These can't wait: a structure must not outlive any of its clusters, and one without is seen as its stand-in.
        for ( u32 index{}; index < count; ++index ) {
            if ( const auto &mesh{ mMeshes[index] }; mesh.mIsChanged && ( mesh.mHasLost || !mesh.mStructure ) ) {
                PlanMesh( world, index );
            }
        }

        if ( mFrame % kRefineInterval != 0 ) {
            return;
        }

        usize groups{};

        for ( u32 step{}; step < count && groups < kMostRefinedGroups; ++step ) {
            const auto index{ ( mNextMesh + step ) % count };

            if ( mMeshes[index].mIsChanged ) {
                groups += mMeshes[index].mGroups.size();
                PlanMesh( world, index );
            }

            if ( step + 1 == count || groups >= kMostRefinedGroups ) {
                mNextMesh = ( index + 1 ) % count;
            }
        }
    }

    auto VirtualRayGeometry::PlanMesh( const VirtualGeometryWorld &world, const u32 index ) -> void {
        auto &mesh{ mMeshes[index] };

        // A group counts once all of its simpler versions do, as in the VirtualGeometryWorld, so that there is exactly
        // one level everywhere: a cluster is left out where the group it was made from takes its place.
        eastl::vector<ubyte> isTraced( mesh.mGroups.size(), 0 );

        for ( const auto local: mesh.mOrder ) {
            const auto coarser{ mesh.mSource->GetCoarser( local ) };
            isTraced[local] = mesh.mGroups[local].mState == GroupState::eBuilt &&
                              eastl::all_of( coarser.begin(), coarser.end(), [&isTraced]( const u32 other ) { return isTraced[other] != 0; } );
        }

        eastl::vector<rhi::DeviceAddress> clusters{};
        bool isWhole{ true };

        for ( const auto local: mesh.mOrder ) {
            // The simplest groups are the least that a mesh needs.
            isWhole &= isTraced[local] != 0 || !mesh.mSource->GetCoarser( local ).empty();

            if ( isTraced[local] == 0 ) {
                continue;
            }

            const auto counts{ world.GetClusters( index, local ) };

            for ( u32 cluster{}; cluster < counts.size(); ++cluster ) {
                const auto finer{ counts[cluster].mFinerGroup };
                const auto address{ mesh.mGroups[local].mAddresses[cluster] };

                if ( address != 0 && ( finer == kVirtualNoIndex || isTraced[finer] == 0 ) ) {
                    clusters.push_back( address );
                }
            }
        }

        mesh.mIsChanged = false;
        mesh.mHasLost = false;
        const bool wasTraced{ mesh.mStructure };
        mesh.mStructure = {};

        if ( isWhole && !clusters.empty() ) {
            mesh.mStructure = RenderSystem::Get()->GetGpuDevice()->CreateAccelStructure( rhi::AccelStructureCreateDescription{
                .mType = rhi::AccelStructureType::eClusters,
                .mClusters = eastl::move( clusters ),
            } );
            mPlan.mStructures.push_back( mesh.mStructure );
        }

        ++mRevision;
        mMeshRevision += wasTraced != static_cast<bool>( mesh.mStructure ) ? 1 : 0;
    }

    auto VirtualRayGeometry::Prepare( const VirtualGeometryWorld &world ) -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Ray tracing" };

        ++mFrame;
        mPlan = {};

        if ( mLastUse == 0 || mLastUse + kPatience < mFrame ) {
            if ( !mMeshes.empty() ) {
                Clear();
            }

            return;
        }

        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        FollowMeshes( world );

        if ( mFrame % kRefineInterval == 0 ) {
            GiveBack();
            Rank();
        }

        // It may always get finer, so it wants whatever it can have.
        usize held{};

        for ( const auto &chunk: mChunks ) {
            held += GetChunkBytes( chunk );
        }

        RenderSystem::Get()->GetMemoryShares().Report( MemoryUser::eRayClusters, held, device->GetMemoryTotal() );
        TakeAnswers();
        PlanBuilds( world );
        PlanMeshes( world );
    }

    // ------------------------------------------------------------------------------------
    // The GPU Device's part
    // ------------------------------------------------------------------------------------

    auto VirtualRayGeometry::Register( FrameGraph &graph ) -> void {
        if ( !IsSupported() ) {
            return;
        }

        mJobBuffer = graph.Create( FGBufferDescription{}
            .SetName( "VirtualRayClusters_Jobs" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( kMostJobs * sizeof( Job ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        mCornerBuffer = graph.Create( FGBufferDescription{}
            .SetName( "VirtualRayClusters_Corners" )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::AccelStructureBuildInput )
            .SetSizeBytes( kMostJobs * kUnpackedBytes )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        mPipeline = graph.CreateCompute( "VirtualRayClusters_Pipeline", "VirtualRayClusters_Comp.slang" );

        const auto hasJobs{ [this] {
            return !mPlan.mJobs.empty();
        } };

        graph.AddTask( FGTask::Transfer( "VirtualRayClusters_Upload", kPassGroup )
            .CopyDestination( mJobBuffer )
            .RunsWhen( hasJobs )
            .Executes( [this]( TransferContext &context ) {
                context.UploadArray( mJobBuffer, 0, mPlan.mJobs );
            } ) );

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        auto unpack{ FGTask::Compute( "VirtualRayClusters_Unpack", kPassGroup ) };

        for ( const auto buffer: { mJobBuffer, scene.mSceneBuffer, scene.mVirtualMeshBuffer, scene.mVirtualGroupBuffer, scene.mVirtualPageBuffer, scene.mVirtualPartBuffer } ) {
            unpack.Reads( FGPipelineStage::eComputeShader, buffer );
        }

        graph.AddTask( unpack.Writes( mCornerBuffer )
            .RunsWhen( hasJobs )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                // Matches Parameters in VirtualRayClusters_Comp.slang.
                struct Parameters {
                    u64 mScene{};
                    u64 mJobs{};
                    u64 mCorners{};
                };

                context.Bind( mPipeline );
                context.SetParameters( Parameters{
                    .mScene = context.GetAddress( blackboard.Get<GeometrySceneInfo>().mSceneBuffer ),
                    .mJobs = context.GetAddress( mJobBuffer ),
                    .mCorners = context.GetAddress( mCornerBuffer ),
                } );
                context.Dispatch( static_cast<u32>( mPlan.mJobs.size() ), 1, 1 );
            } ) );

        graph.AddTask( FGTask::RayTracing( "VirtualRayClusters_Build", kPassGroup )
            .Reads( FGPipelineStage::eAccelStructBuildInput, mCornerBuffer )
            .KeepAlive()
            .RunsWhen( [this] { return !mPlan.mJobs.empty() || !mPlan.mStructures.empty(); } )
            .Executes( [this]( RayTracingContext &context ) {
                Build( context );
            } ) );
    }

    auto VirtualRayGeometry::Build( RayTracingContext &context ) -> void {
        const memory::AllocationScope memoryOwner{ "Renderer/Ray tracing" };

        const auto corners{ context.GetAddress( mCornerBuffer ) };

        for ( usize index{}; index < mPlan.mClusters.size(); ++index ) {
            mPlan.mClusters[index].mVertices = corners + index * kUnpackedBytes;
            mPlan.mClusters[index].mIndices = mPlan.mClusters[index].mVertices + kCornerOffset;
        }

        const auto measured{ mPlan.mClusters.begin() + static_cast<ptrdiff_t>( mPlan.mBuildCount ) };

        if ( measured != mPlan.mClusters.end() ) {
            auto *device{ RenderSystem::Get()->GetGpuDevice() };
            Question question{
                .mGroups = eastl::move( mPlan.mAsked ),
                .mSizes = device->CreateBuffer( rhi::BufferCreateDescription{}
                    .SetName( "Ray-Tracing Cluster Sizes Readback" )
                    .SetByteSize( static_cast<usize>( mPlan.mClusters.end() - measured ) * sizeof( u32 ) )
                    .SetHeapType( rhi::HeapType::eReadback )
                    .SetBufferUsage( rhi::BufferUsageFlagsBits::CopyDest ) ),
                .mAnswered = device->CreateQueryPool( rhi::QueryPoolDescription{
                    .mType = rhi::QueryType::eTimestamp,
                    .mCount = 1,
                } ),
            };
            context.MeasureClusters( { measured, mPlan.mClusters.end() }, question.mSizes, question.mAnswered );
            mQuestions.push_back( eastl::move( question ) );
        }

        // One without triangles, from a page that couldn't be read, stays out.
        eastl::vector<rhi::ClusterGeometry> built{ mPlan.mClusters.begin(), measured };
        built.erase( eastl::remove_if( built.begin(), built.end(), []( const rhi::ClusterGeometry &cluster ) { return cluster.mTarget == 0; } ), built.end() );
        context.BuildClusters( built, mPlan.mStructures );
        mPlan = {};
    }

}// namespace mikoto::graphics
