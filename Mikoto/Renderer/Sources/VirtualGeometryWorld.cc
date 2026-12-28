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
#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Memory/HeapAllocator.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryArena.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/VirtualGeometry/VirtualGeometryWorld.hh>

#include <Threading/TaskService.hh>

namespace mikoto::renderer {

    using namespace core;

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
}// namespace mikoto::renderer
