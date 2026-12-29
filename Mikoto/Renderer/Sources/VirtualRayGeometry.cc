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


#include <cmath>

#include <EASTL/algorithm.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Memory/Allocator.hh>
#include <Memory/HeapAllocator.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/VirtualGeometry/VirtualRayGeometry.hh>

namespace mikoto::renderer {

    using namespace core;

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
    // The graphics card's part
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
        mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "VirtualRayClusters_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "VirtualRayClusters_Comp.slang", FGStageType::eCompute ) );

        const auto hasJobs{ [this] {
            return !mPlan.mJobs.empty();
        } };

        graph.AddTask( FGTask::Transfer( "VirtualRayClusters_Upload", kPassGroup )
            .CopyDestination( mJobBuffer )
            .RunsWhen( hasJobs )
            .Executes( [this]( TransferContext &context, Blackboard & ) {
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
            .Executes( [this]( RayTracingContext &context, Blackboard & ) {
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
}// namespace mikoto::renderer
