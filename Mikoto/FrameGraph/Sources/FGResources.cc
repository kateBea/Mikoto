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
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <FrameGraph/FGResources.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Memory/HeapAllocator.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace mikoto::rhi;

    // =================================================
    // What a resource is, and the state it is in
    // =================================================

    auto FGCachedBottomLevel::CanReuse( const FGAccelerationGeometry &geometry ) const -> bool {
        return geometry.mRevision && mRevision == geometry.mRevision && mShape == geometry.mShape && mStructure &&
               mIndexCount == geometry.mIndexCount && mVertexCount == geometry.mVertexCount &&
               mVertexStride == geometry.mVertexStride;
    }

    auto FGCachedBottomLevel::CanUpdate( const FGAccelerationGeometry &geometry, const rhi::BufferHandle &vertices, const rhi::BufferHandle &indices ) const -> bool {
        return mStructure && mShape != 0 && mShape == geometry.mShape && mVertices == vertices && mIndices == indices && mFirstIndex == geometry.mFirstIndex &&
               mIndexCount == geometry.mIndexCount && mVertexOffset == geometry.mVertexOffset && mVertexCount == geometry.mVertexCount &&
               mVertexStride == geometry.mVertexStride && mOpacityMicromap == geometry.mOpacityMicromap;
    }

    auto FGSharedAccelerationStorage::HasCompactedSizes() const -> bool {
        for ( const auto &pending: mCompactions ) {
            eastl::vector<core::u64> sizes( pending.mStructures.size() );

            if ( pending.mSizes->Read( 0, sizes ) ) {
                return true;
            }
        }

        return false;
    }

    auto FGResource::GetBarrierHistory() -> FGBarrierHistory & {
        return const_cast<FGBarrierHistory &>( eastl::as_const( *this ).GetBarrierHistory() );
    }

    auto FGResource::GetBarrierHistory() const -> const FGBarrierHistory & {
        if ( mSharedTexture ) {
            return mSharedTexture->mBarrierHistory;
        }

        return mSharedBuffer ? mSharedBuffer->mBarrierHistory : mBarrierHistory;
    }

    auto FGResource::SetFirstUsage( const rhi::ResourceUsage &usage ) -> void {
        auto &history{ GetBarrierHistory() };

        if ( history.mIsValid ) {
            return;
        }

        if ( usage.mLayout == rhi::TextureLayoutBits::Unknown ) {
#if MIKOTO_DEBUG
            if ( auto *texture{ core::checked_cast<rhi::ITexture *>( mResource.GetPtr() ) }; texture->IsCopied() ) {
                MKT_CORE_LOGGER_ERROR( "The texture '{}' has contents, but was brought into a graph without the usage it is in: they may be lost.",
                    texture->GetDebugName() );
            }
#endif

            return;
        }

        history = {
            .mUsage = usage,
            .mIsValid = true,
        };
    }

    auto FGBarrierHistory::Next( const rhi::ResourceUsage &usage, const bool concurrentWrite ) const -> FGBarrierHistory {
        FGBarrierHistory next{
            .mUsage = usage,
            .mIsValid = true,
            .mConcurrentWrite = concurrentWrite,
        };

        // A run of concurrent writes keeps every writer's scope, as reads do.
        const bool isRun{ mConcurrentWrite && concurrentWrite };
        const bool areReads{ !( ( mUsage.mAccess | usage.mAccess ) & rhi::BarrierAccessFlagsBits::Writes ) };

        if ( mIsValid && mUsage.mLayout == usage.mLayout && ( isRun || areReads ) ) {
            next.mUsage.mStages |= mUsage.mStages;
            next.mUsage.mAccess |= mUsage.mAccess;
        }

        return next;
    }

    auto GetUseScope( FGResourceType type, const FGResourceTrack &usage ) -> FGBarrierHistory {
        FGBarrierHistory scope{
            .mUsage = GetResourceUsage( type, usage.mStages.front(), usage.mAccess ),
            .mIsValid = true,
            .mConcurrentWrite = usage.mAccess == FGResourceAccess::eWriteConcurrent,
        };

        // All of them in one layout ( AddPassUse ).
        for ( const auto stage: usage.mStages ) {
            const auto other{ GetResourceUsage( type, stage, usage.mAccess ) };

            scope.mUsage.mStages |= other.mStages;
            scope.mUsage.mAccess |= other.mAccess;
        }

        return scope;
    }

    auto AreSharedReads( const FGBarrierHistory &first, const FGBarrierHistory &second ) -> bool {
        const bool writes{ static_cast<bool>( ( first.mUsage.mAccess | second.mUsage.mAccess ) & rhi::BarrierAccessFlagsBits::Writes ) };
        const bool concurrent{ first.mConcurrentWrite && second.mConcurrentWrite };

        return ( !writes || concurrent ) && first.mUsage.mLayout == second.mUsage.mLayout;
    }

    // =================================================
    // Memory shared within a frame
    // =================================================

    // Entries with no observed use stay resident for the whole frame.
    static constexpr FGTransientLifetime kWholeFrame{ .mFirst = 0, .mLast = ~0u };

    auto FGTransientLifetime::Include( core::u32 passIndex ) -> void {
        mFirst = eastl::min( mFirst, passIndex );
        mLast = eastl::max( mLast, passIndex );
    }

    auto FGTransientLifetime::Merge( const FGTransientLifetime& other ) -> void {
        if ( !other.IsValid() ) {
            return;
        }

        if ( !IsValid() ) {
            *this = other;
            return;
        }

        mFirst = eastl::min( mFirst, other.mFirst );
        mLast = eastl::max( mLast, other.mLast );
    }

    auto FGTransientLifetime::IsValid() const -> bool {
        return mFirst <= mLast;
    }

    auto FGTransientLifetime::Contains( const FGTransientLifetime& other ) const -> bool {
        if ( !other.IsValid() ) {
            return true;
        }

        return IsValid() && mFirst <= other.mFirst && other.mLast <= mLast;
    }

    auto FGTransientLifetime::Overlaps( const FGTransientLifetime& other ) const -> bool {
        return mFirst <= other.mLast && other.mFirst <= mLast;
    }

    FGTransientAllocator::FGTransientAllocator( rhi::IGpuDevice* device )
        : mDevice{ device } {
    }

    auto FGTransientAllocator::SetAliasingEnabled( bool enabled ) -> void {
        if ( mAliasingEnabled != enabled ) {
            mAliasingEnabled = enabled;
            mIsDirty = true;
        }
    }

    auto FGTransientAllocator::Register( FGResourceHandle handle, const rhi::TextureCreateDescription& description ) -> void {
        MKT_BEGIN_PROFILER();

        mEntryIndices.emplace( handle, mEntries.size() );
        mEntries.push_back( Entry{
            .mHandle = handle,
            .mDescription = description,
            .mRequirements = mDevice->GetMemoryRequirements( description ),
        } );

        mIsDirty = true;
    }

    auto FGTransientAllocator::Update( const ankerl::unordered_dense::map<FGResourceHandle, FGTransientLifetime>& lifetimes, core::u64 orderVersion )
        -> eastl::vector<eastl::pair<FGResourceHandle, rhi::TextureHandle>> {
        MKT_BEGIN_PROFILER();

        bool changed{ mIsDirty };

        if ( orderVersion != mOrderVersion ) {
            mOrderVersion = orderVersion;
            mOrderFrames = 0;

            for ( auto& entry: mEntries ) {
                entry.mOrderLifetime = {};
            }
        }

        bool grew{};

        for ( auto& entry: mEntries ) {
            const auto observed{ lifetimes.find( entry.mHandle ) };

            if ( observed == lifetimes.end() ) {
                continue;
            }

            entry.mOrderLifetime.Merge( observed->second );

            if ( entry.mLifetime.Contains( observed->second ) ) {
                continue;
            }

            entry.mLifetime.Merge( observed->second );
            grew = true;
        }

        // Once the order has stayed, drop what earlier orders added. Only once per order:
        // the count stops at kSettleFrames.
        if ( !grew && mOrderFrames < kSettleFrames && ++mOrderFrames == kSettleFrames ) {
            for ( auto& entry: mEntries ) {
                if ( entry.mOrderLifetime.IsValid() && !entry.mOrderLifetime.Contains( entry.mLifetime ) ) {
                    entry.mLifetime = entry.mOrderLifetime;
                    grew = true;
                }
            }
        }
        else if ( grew ) {
            mOrderFrames = 0;
        }

        // Dedicated textures never overlap, so their storage is independent of lifetimes.
        changed |= grew && IsAliasing();

        if ( !changed ) {
            return {};
        }

        Place();
        mIsDirty = false;

        return CreateTextures();
    }

    auto FGTransientAllocator::GetPlacement( const FGResourceHandle handle ) const -> eastl::optional<FGTransientPlacement> {
        const auto found{ mEntryIndices.find( handle ) };

        if ( found == mEntryIndices.end() ) {
            return eastl::nullopt;
        }

        const auto& entry{ mEntries[found->second] };
        return FGTransientPlacement{
            .mBlock = entry.mGroup,
            .mOffset = entry.mOffset,
            .mSize = entry.mRequirements.mSize,
            .mLifetime = entry.mLifetime.IsValid() ? entry.mLifetime : kWholeFrame,
        };
    }

    auto FGTransientAllocator::GetBlockSizes() const -> eastl::vector<core::u64> {
        eastl::vector<core::u64> sizes{};

        for ( const auto& group: mGroups ) {
            sizes.push_back( group.mSize );
        }

        return sizes;
    }

    auto FGTransientAllocator::Place() -> void {
        MKT_BEGIN_PROFILER();

        mGroups.clear();

        if ( !IsAliasing() ) {
            return;
        }

        // Daxa sorts by size so large targets claim offsets first; ties fall to the
        // longest lifetime, then the handle, for a deterministic layout.
        eastl::vector<core::usize> order( mEntries.size() );

        for ( core::usize index{}; index < order.size(); ++index ) {
            order[index] = index;
        }

        const auto lifetimeOf{ [this]( core::usize index ) -> FGTransientLifetime {
            const auto& lifetime{ mEntries[index].mLifetime };
            return lifetime.IsValid() ? lifetime : kWholeFrame;
        } };

        eastl::sort( order.begin(), order.end(), [this, &lifetimeOf]( core::usize left, core::usize right ) {
            const auto& a{ mEntries[left] };
            const auto& b{ mEntries[right] };

            if ( a.mRequirements.mSize != b.mRequirements.mSize ) {
                return a.mRequirements.mSize > b.mRequirements.mSize;
            }

            const auto lengthA{ lifetimeOf( left ).mLast - lifetimeOf( left ).mFirst };
            const auto lengthB{ lifetimeOf( right ).mLast - lifetimeOf( right ).mFirst };

            if ( lengthA != lengthB ) {
                return lengthA > lengthB;
            }

            return a.mHandle < b.mHandle;
        } );

        // Per group, the entries placed so far.
        eastl::vector<eastl::vector<core::usize>> placed{};

        for ( const auto index: order ) {
            auto& entry{ mEntries[index] };
            const auto& requirements{ entry.mRequirements };

            // Heap category and memory types must match to share a block.
            core::u32 groupIndex{};

            for ( ; groupIndex < mGroups.size(); ++groupIndex ) {
                const auto& group{ mGroups[groupIndex] };

                if ( group.mClass == requirements.mClass && group.mMemoryTypeBits == requirements.mMemoryTypeBits ) {
                    break;
                }
            }

            if ( groupIndex == mGroups.size() ) {
                mGroups.push_back( Group{
                    .mClass = requirements.mClass,
                    .mMemoryTypeBits = requirements.mMemoryTypeBits,
                } );
                placed.emplace_back();
            }

            auto& group{ mGroups[groupIndex] };
            auto& neighbours{ placed[groupIndex] };

            // Only entries alive at the same time constrain the offset.
            eastl::vector<core::usize> overlapping{};
            const auto lifetime{ lifetimeOf( index ) };

            for ( const auto other: neighbours ) {
                if ( lifetimeOf( other ).Overlaps( lifetime ) ) {
                    overlapping.push_back( other );
                }
            }

            eastl::sort( overlapping.begin(), overlapping.end(), [this]( core::usize left, core::usize right ) {
                return mEntries[left].mOffset < mEntries[right].mOffset;
            } );

            const auto alignment{ eastl::max<core::usize>( 1, requirements.mAlignment ) };
            core::usize offset{};

            for ( const auto other: overlapping ) {
                const auto& occupied{ mEntries[other] };

                if ( offset + requirements.mSize <= occupied.mOffset ) {
                    break;
                }

                offset = eastl::max( offset, core::align( occupied.mOffset + occupied.mRequirements.mSize, alignment ) );
            }

            entry.mOffset = offset;
            entry.mGroup = groupIndex;

            group.mAlignment = eastl::max( group.mAlignment, alignment );
            group.mSize = eastl::max( group.mSize, offset + requirements.mSize );

            neighbours.push_back( index );
        }
    }

    auto FGTransientAllocator::CreateTextures() -> eastl::vector<eastl::pair<FGResourceHandle, rhi::TextureHandle>> {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Render targets" };

        eastl::vector<eastl::pair<FGResourceHandle, rhi::TextureHandle>> textures{};
        textures.reserve( mEntries.size() );

        const auto placementCount{ mStatistics.mPlacementCount + 1 };
        mStatistics = FGTransientStatistics{
            .mTextureCount = core::as<core::u32>( mEntries.size() ),
            .mPlacementCount = placementCount,
            .mIsAliasing = IsAliasing(),
        };

        for ( const auto& entry: mEntries ) {
            mStatistics.mRequestedBytes += entry.mRequirements.mSize;
        }

        if ( !IsAliasing() ) {
            for ( const auto& entry: mEntries ) {
                textures.emplace_back( entry.mHandle, mDevice->CreateTexture( entry.mDescription ) );
            }

            mStatistics.mCommittedBytes = mStatistics.mRequestedBytes;
            return textures;
        }

        eastl::vector<rhi::GpuMemoryBlockHandle> blocks{};
        blocks.reserve( mGroups.size() );

        for ( core::u32 index{}; index < mGroups.size(); ++index ) {
            const auto& group{ mGroups[index] };
            auto block{ mDevice->CreateMemoryBlock( rhi::GpuMemoryBlockDescription{
                .mName = string::Format( "FrameGraph Transients {}", index ),
                .mSize = group.mSize,
                .mAlignment = group.mAlignment,
                .mMemoryTypeBits = group.mMemoryTypeBits,
                .mClass = group.mClass,
            } ) };

            if ( block ) {
                mStatistics.mCommittedBytes += block->GetSize();
                ++mStatistics.mBlockCount;
            }

            blocks.push_back( eastl::move( block ) );
        }

        for ( const auto& entry: mEntries ) {
            // An empty block (allocation refused) falls back to a dedicated texture.
            const auto& block{ blocks[entry.mGroup] };

            if ( !block ) {
                mStatistics.mCommittedBytes += entry.mRequirements.mSize;
            }

            textures.emplace_back( entry.mHandle, mDevice->CreatePlacedTexture( entry.mDescription, block, entry.mOffset ) );
        }

        MKT_CORE_LOGGER_INFO( "Frame graph transients: {} textures, {:.1f} MiB requested, {:.1f} MiB committed in {} blocks.",
            mStatistics.mTextureCount,
            core::as<core::f64>( mStatistics.mRequestedBytes ) / ( 1024.0 * 1024.0 ),
            core::as<core::f64>( mStatistics.mCommittedBytes ) / ( 1024.0 * 1024.0 ),
            mStatistics.mBlockCount );

        return textures;
    }

    auto FGTransientAllocator::IsAliasing() const -> bool {
        return mAliasingEnabled && mDevice->SupportsPlacedResources();
    }

    auto FGTransientAllocator::IsEmpty() const -> bool {
        return mEntries.empty();
    }

    auto FGTransientAllocator::IsTransient( FGResourceHandle handle ) const -> bool {
        return mEntryIndices.contains( handle );
    }

    auto FGTransientAllocator::GetSize( FGResourceHandle handle ) const -> core::usize {
        const auto found{ mEntryIndices.find( handle ) };

        return found == mEntryIndices.end() ? 0 : mEntries[found->second].mRequirements.mSize;
    }

    auto FGTransientAllocator::GetStatistics() const -> const FGTransientStatistics& {
        return mStatistics;
    }

    // =================================================
    // All of a graph
    // =================================================

    FGResourcePreparationContext::FGResourcePreparationContext( FGResources &resources )
        : mResources{ resources } {
    }

    auto FGResourcePreparationContext::ReplaceBufferStorage( FGBufferHandle buffer, core::usize bytes ) -> void {
        mResources.ReplaceBufferStorage( buffer, bytes );
    }

    auto FGResourcePreparationContext::EnsureBufferCapacity( FGBufferHandle buffer, core::usize bytes ) -> bool {
        return mResources.GrowBuffer( buffer, bytes );
    }

    auto FGResourcePreparationContext::ResizeTexture( FGTextureHandle texture, core::u32 width, core::u32 height ) -> void {
        mResources.ResizeTexture( texture, width, height );
    }

    auto FGResourcePreparationContext::GetDeviceBufferAddress( FGBufferHandle buffer ) -> rhi::DeviceAddress {
        return mResources.GetGpuDeviceAddress( buffer );
    }

    FGResources::FGResources( rhi::IGpuDevice *device )
        : mDevice{ device },
          mTransients{ device } {
        MKT_ASSERT( mDevice, "Frame graph resources need a device." );
    }

    auto FGResources::Add( const FGResourceType type, const eastl::string_view name, FGResourceDescription description ) -> FGResource & {
        auto &resource{ Allocate( type ) };
        resource.mName = name;
        resource.mDescription = eastl::move( description );

        return resource;
    }

    auto FGResources::AddTransient( const rhi::TextureCreateDescription &description ) -> FGResource & {
        auto &resource{ Add( FGResourceType::eTexture, description.mName, description ) };

        // The compiler never builds it; the transient allocator places it before execution.
        resource.mIsTransient = true;
        resource.mNeedsRebuild = false;
        mTransients.Register( resource.mResourceID, description );

        return resource;
    }

    auto FGResources::Import( const FGResourceType type, core::Ref<core::Resource> object, const eastl::string_view name ) -> FGResource & {
        // Known objects keep their name and what the graph knows about them.
        auto &resource{ Allocate( type, object.GetPtr() ) };

        if ( !resource.mIsImported && !resource.mResource ) {
            resource.mName = name;
            resource.mIsImported = true;
        }

        resource.mResource = object;
        mFrameImports.erase( resource.mResourceID );

        return resource;
    }

    auto FGResources::ImportForFrame( const FGResourceType type, core::Ref<core::Resource> object, const eastl::string_view name ) -> FGResource & {
        const bool isKnown{ Find( object.GetPtr() ) != kInvalidResourceHandle };
        auto &resource{ Allocate( type, object.GetPtr() ) };
        resource.mResource = object;

        if ( !isKnown ) {
            resource.mName = name;
            resource.mIsImported = true;
            mFrameImports.insert( resource.mResourceID );
        }

        if ( mFrameImports.contains( resource.mResourceID ) ) {
            mUsedFrameImports.insert( resource.mResourceID );
        }

        return resource;
    }

    auto FGResources::ImportTextures( const eastl::string_view name, FGTextureListSource source ) -> FGTextureListHandle {
        mTextureLists.push_back( TextureList{ .mName = eastl::string{ name }, .mSource = eastl::move( source ) } );

        const auto count{ static_cast<u32>( mTextureLists.size() ) };
        mListOrder.emplace_back( true, count - 1 );

        return { count };
    }

    auto FGResources::ImportBuffers( const eastl::string_view name, FGBufferListSource source ) -> FGBufferListHandle {
        mBufferLists.push_back( BufferList{ .mName = eastl::string{ name }, .mSource = eastl::move( source ) } );

        const auto count{ static_cast<u32>( mBufferLists.size() ) };
        mListOrder.emplace_back( false, count - 1 );

        return { count };
    }

    auto FGResources::GetTextures( const FGTextureListHandle list ) const -> const eastl::vector<FGTextureHandle> & {
        MKT_ASSERT( list.mHandle != 0 && list.mHandle <= mTextureLists.size(), "A list of textures that the graph doesn't know." );
        return mTextureLists[list.mHandle - 1].mTextures;
    }

    auto FGResources::GetBuffers( const FGBufferListHandle list ) const -> const eastl::vector<FGBufferHandle> & {
        MKT_ASSERT( list.mHandle != 0 && list.mHandle <= mBufferLists.size(), "A list of buffers that the graph doesn't know." );
        return mBufferLists[list.mHandle - 1].mBuffers;
    }

    auto FGResources::ResolveTextures( TextureList &list ) -> void {
        list.mTextures.clear();

        for ( const auto &entry: list.mSource() ) {
            if ( !entry.mTexture && !entry.mShared ) {
                MKT_THROW_INVALID_ARGUMENT( string::Format( "The source of '{}' has an entry without a texture.", list.mName.c_str() ) );
            }

            auto &resource{ ImportForFrame( FGResourceType::eTexture, entry.mShared ? entry.mShared->mTexture : entry.mTexture, list.mName ) };
            resource.SetFirstUsage( entry.mInitialUsage );

            if ( entry.mShared ) {
                resource.mSharedTexture = entry.mShared;
            }

            if ( entry.mStorage ) {
                const auto storage{ GetStorage( ImportForFrame( FGResourceType::eTexture, entry.mStorage, list.mName ).mResourceID ) };

                if ( resource.mStorage != kInvalidResourceHandle && resource.mStorage != storage ) {
                    MKT_THROW_INVALID_ARGUMENT( "The same texture view cannot name different storage images." );
                }

                if ( storage != resource.mResourceID ) {
                    resource.mStorage = storage;
                }
            }

            list.mTextures.push_back( { resource.mResourceID } );
        }
    }

    auto FGResources::ResolveBuffers( BufferList &list ) -> void {
        list.mBuffers.clear();

        for ( const auto &entry: list.mSource() ) {
            const auto buffer{ entry.mShared ? entry.mShared->mBuffer : entry.mBuffer };

            if ( !buffer ) {
                MKT_THROW_INVALID_ARGUMENT( string::Format( "The source of '{}' has an entry without a buffer.", list.mName.c_str() ) );
            }

            auto &resource{ ImportForFrame( FGResourceType::eBuffer, buffer, list.mName ) };

            if ( entry.mShared ) {
                resource.mSharedBuffer = entry.mShared;
            }

            list.mBuffers.push_back( { resource.mResourceID } );
        }
    }

    auto FGResources::ResolveLists() -> void {
        mUsedFrameImports.clear();

        for ( const auto &[isTextures, index]: mListOrder ) {
            if ( isTextures ) {
                ResolveTextures( mTextureLists[index] );
            }
            else {
                ResolveBuffers( mBufferLists[index] );
            }
        }
    }

    auto FGResources::ReleaseUnusedImports() -> eastl::vector<FGResourceHandle> {
        eastl::vector<FGResourceHandle> released{};

        for ( auto entry{ mFrameImports.begin() }; entry != mFrameImports.end(); ) {
            if ( mUsedFrameImports.contains( *entry ) ) {
                ++entry;
                continue;
            }

            released.push_back( *entry );
            Free( *entry );
            entry = mFrameImports.erase( entry );
        }

        PruneRetiredImports();
        return released;
    }

    auto FGResources::ResetTransientHistories() -> void {
        for ( const auto &[handle, resource]: mResources ) {
            if ( resource->mIsTransient ) {
                resource->GetBarrierHistory() = {};
            }
        }
    }

    auto FGResources::Contains( const FGResourceHandle handle ) const -> bool {
        return mResources.contains( handle );
    }

    auto FGResources::GetStorage( const FGResourceHandle handle ) const -> FGResourceHandle {
        const auto storage{ Get( handle ).mStorage };
        return storage != kInvalidResourceHandle ? storage : handle;
    }

    auto FGResources::GetAccessHistory( const FGResourceHandle handle ) const -> const FGBarrierHistory * {
        return MKT_ADDRESSOF( Get( GetStorage( handle ) ).GetBarrierHistory() );
    }

    auto FGResources::Find( const core::Resource *resource ) const -> FGResourceHandle {
        const auto found{ mImportedResources.find( const_cast<core::Resource *>( resource ) ) };
        return resource && found != mImportedResources.end() ? found->second : kInvalidResourceHandle;
    }

    auto FGResources::GetTransients() -> FGTransientAllocator & {
        return mTransients;
    }

    auto FGResources::GetTransients() const -> const FGTransientAllocator & {
        return mTransients;
    }

    auto FGResources::Get( FGResourceHandle handle ) -> FGResource & {
        MKT_ASSERT( mResources.contains( handle ), "Resource with ID does not exist" );
        return *mResources.at( handle );
    }

    auto FGResources::Get( FGResourceHandle handle ) const -> const FGResource & {
        MKT_ASSERT( mResources.contains( handle ), "Resource with ID does not exist" );
        return *mResources.at( handle );
    }

    auto FGResources::GetBufferMappedAddress( FGBufferHandle handle ) const -> const void * {
        MKT_BEGIN_PROFILER();
        auto &resource{ Get( handle.mHandle ) };
        rhi::BufferHandle buffer{ resource.mResource };
        return mDevice->Map( buffer.GetPtr() );// Maps whole buffer, not parts of it
    }

    auto FGResources::Allocate( FGResourceType type, core::Resource *resource ) -> FGResource & {
        MKT_BEGIN_PROFILER();
        std::lock_guard lock{ mResourceMutex };

        const auto it{ mImportedResources.find( resource ) };

        if ( it != mImportedResources.end() ) {
            return *mResources[it->second];
        }

        auto id{ ++mResourceCount };

        if ( resource ) {
            mImportedResources[resource] = id;
        }

        auto &result{ mResources[id] = eastl::make_unique<FGResource>(
                          FGResource{
                              .mResourceID = id,
                              .mType = type,
                              .mNeedsRebuild = resource == nullptr,
                          } ) };

        // A resource imported before resumes from the access history it was retired with.
        if ( const auto retired{ mRetiredImports.find( resource ) }; resource && retired != mRetiredImports.end() ) {
            result->GetBarrierHistory() = retired->second.mHistory;
            mRetiredImports.erase( retired );
        }

        return *result;
    }

    auto FGResources::SetResource( FGResourceHandle handle, core::Ref<core::Resource> resource ) -> void {
        const std::lock_guard lock{ mResourceMutex };
        auto &entry{ *mResources.at( handle ) };

        if ( entry.mSharedAcceleration ) {
            entry.mSharedAcceleration->mStructure = resource;
        }
        if ( entry.mSharedBuffer ) {
            entry.mSharedBuffer->mBuffer = resource;
        }
        RefreshImportedResource( entry, eastl::move( resource ) );
        entry.GetBarrierHistory() = {};
        entry.mNeedsRebuild = false;
    }

    auto FGResources::SwapResourceStorage( FGResourceHandle first, FGResourceHandle second ) -> void {
        const std::lock_guard lock{ mResourceMutex };
        auto &a{ *mResources.at( first ) };
        auto &b{ *mResources.at( second ) };

        const auto storage{ a.mResource };
        a.mResource = b.mResource;
        b.mResource = storage;

        const auto history{ a.mBarrierHistory };
        a.mBarrierHistory = b.mBarrierHistory;
        b.mBarrierHistory = history;

        // Allocation lookups follow the storage to its new handle.
        if ( a.mResource ) {
            mImportedResources.insert_or_assign( a.mResource.GetPtr(), first );
        }

        if ( b.mResource ) {
            mImportedResources.insert_or_assign( b.mResource.GetPtr(), second );
        }
    }

    auto FGResources::ImportBuffer( const eastl::string_view name, FGBufferImportSource source ) -> FGBufferHandle {
        if ( !source ) {
            MKT_THROW_INVALID_ARGUMENT( "A deferred buffer import requires a resource source." );
        }

        auto &entry{ Add( FGResourceType::eBuffer, name, {} ) };
        entry.mIsImported = true;
        entry.mIsDeferredImport = true;
        entry.mNeedsRebuild = false;
        mBufferImports.emplace( entry.mResourceID, eastl::move( source ) );
        return { entry.mResourceID };
    }

    auto FGResources::ImportAccelerationStructure( const eastl::string_view name, FGAccelerationImportSource source ) -> FGAccelerationStructureHandle {
        if ( !source ) {
            MKT_THROW_INVALID_ARGUMENT( "A deferred acceleration import requires a resource source." );
        }

        auto &entry{ Add( FGResourceType::eAccelerationStructure, name, {} ) };
        entry.mIsImported = true;
        entry.mIsDeferredImport = true;
        entry.mNeedsRebuild = false;
        mAccelerationImports.emplace( entry.mResourceID, eastl::move( source ) );
        return { entry.mResourceID };
    }

    auto FGResources::RefreshImportedResource( FGResource &entry, core::Ref<core::Resource> resource ) -> void {
        if ( entry.mResource.GetPtr() == resource.GetPtr() ) {
            return;
        }

        if ( entry.mResource ) {
            const auto imported{ mImportedResources.find( entry.mResource.GetPtr() ) };
            if ( imported != mImportedResources.end() && imported->second == entry.mResourceID ) {
                mImportedResources.erase( imported );
            }
        }

        entry.mResource = eastl::move( resource );
        if ( entry.mResource ) {
            mImportedResources.try_emplace( entry.mResource.GetPtr(), entry.mResourceID );
        }
    }

    auto FGResources::ResolveImports() -> void {
        // Providers select the current world's storage. Creation is lazy and occurs
        // on the render thread, including for backends requiring context affinity.
        for ( const auto &[handle, source]: mBufferImports ) {
            auto storage{ source() };
            if ( storage && !storage->mBuffer ) {
                storage->mBuffer = mDevice->CreateBuffer( storage->mDescription );
            }

            auto &entry{ Get( handle ) };
            RefreshImportedResource( entry, storage ? core::Ref<core::Resource>{ storage->mBuffer } : core::Ref<core::Resource>{} );
            entry.mSharedBuffer = eastl::move( storage );
        }

        for ( const auto &[handle, source]: mAccelerationImports ) {
            auto storage{ source() };
            auto &entry{ Get( handle ) };
            RefreshImportedResource( entry, storage ? core::Ref<core::Resource>{ storage->mStructure } : core::Ref<core::Resource>{} );
            entry.mSharedAcceleration = eastl::move( storage );
        }
    }

    auto FGResources::Free( FGResourceHandle handle ) -> void {
        MKT_BEGIN_PROFILER();
        std::lock_guard lock{ mResourceMutex };
        const auto found{ mResources.find( handle ) };

        if ( found == mResources.end() ) {
            return;
        }

        const auto imported{ mImportedResources.find( found->second->mResource.GetPtr() ) };
        if ( imported != mImportedResources.end() && imported->second == handle ) {
            // The native resource outlives this record: keep where the GPU left it.
            if ( const auto &history{ found->second->GetBarrierHistory() }; history.mIsValid ) {
                mRetiredImports.insert_or_assign( imported->first, RetiredImport{ .mResource = found->second->mResource, .mHistory = history } );
            }

            mImportedResources.erase( imported );
        }

        mBufferImports.erase( handle );
        mAccelerationImports.erase( handle );
        mResources.erase( found );
    }

    auto FGResources::PruneRetiredImports() -> void {
        MKT_BEGIN_PROFILER();
        std::lock_guard lock{ mResourceMutex };

        // The kept history holds the only reference left: the owner released the resource.
        for ( auto entry{ mRetiredImports.begin() }; entry != mRetiredImports.end(); ) {
            if ( entry->second.mResource->GetRefCount() == 1 ) {
                entry = mRetiredImports.erase( entry );
                continue;
            }

            ++entry;
        }
    }

    auto FGResources::ReplaceBufferStorage( FGBufferHandle handle, core::usize bytes ) -> void {
        auto &resource{ Get( handle.mHandle ) };
        rhi::BufferHandle old{ resource.mResource };

        if ( old->GetHeapType() != rhi::HeapType::eDeviceLocal ) {
            MKT_THROW_RUNTIME_ERROR( "Only device-local graph buffers support storage replacement." );
        }

        // Keep a small minimum allocation because zero-sized RHI buffers are
        // invalid. Capacity is otherwise tied to the live payload, not its peak.
        // Usage added to shared storage after creation takes effect on replacement.
        const auto sharedUsage{ resource.mSharedBuffer ? resource.mSharedBuffer->mDescription.mUsageFlags : rhi::BufferUsageFlagsBits::None };
        auto replacement{ mDevice->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( old->GetDebugName() )
            // Arena growth must retain the index format as well as usage flags.
            .SetFormat( old->GetFormat() )
            .SetBufferUsage( old->GetUsage() | sharedUsage |
                                 rhi::BufferUsageFlagsBits::CopySource |
                                 rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetByteSize( eastl::max<core::usize>( bytes, 65536 ) ) ) };

        RefreshImportedResource( resource, replacement );
        if ( resource.mSharedBuffer ) {
            resource.mSharedBuffer->mBuffer = replacement;
        }
        resource.GetBarrierHistory() = {};
    }

    auto FGResources::ResizeTexture( FGTextureHandle handle, core::u32 width, core::u32 height ) -> void {
        auto &resource{ Get( handle.mHandle ) };
        const rhi::TextureHandle old{ resource.mResource };

        if ( old->GetWidth() == width && old->GetHeight() == height ) {
            return;
        }

        RefreshImportedResource( resource, mDevice->CreateTexture( rhi::TextureCreateDescription{}
            .SetName( old->GetDebugName() )
            .SetWidth( width )
            .SetHeight( height )
            .SetDepth( old->GetDepth() )
            .SetMipCount( old->GetMipLevelCount() )
            .SetDimensions( old->GetDimension() )
            .SetMultisampling( old->GetSampleCount() )
            .SetUsage( old->GetTextureUsage() )
            .SetFormat( old->GetFormat() ) ) );
        resource.GetBarrierHistory() = {};
    }

    auto FGResources::GrowBuffer( FGBufferHandle handle, core::usize bytes ) -> bool {
        auto &resource{ Get( handle.mHandle ) };
        rhi::BufferHandle old{ resource.mResource };

        if ( bytes <= old->GetSizeBytes() ) {
            return false;
        }

        if ( old->GetHeapType() != rhi::HeapType::eDeviceLocal ) {
            MKT_THROW_RUNTIME_ERROR( "Only device-local graph buffers support growth." );
        }

        core::usize capacity{ eastl::max<core::usize>( old->GetSizeBytes(), 65536 ) };

        while ( capacity < bytes ) {
            if ( capacity > eastl::numeric_limits<core::usize>::max() / 2 ) {
                MKT_THROW_RUNTIME_ERROR( "Graph buffer capacity overflow." );
            }

            capacity *= 2;
        }

        ReplaceBufferStorage( handle, capacity );

        return true;
    }

    auto FGResources::GetGpuDeviceAddress( FGBufferHandle handle ) -> core::u64 {
        MKT_BEGIN_PROFILER();

        if ( !mResources.contains( handle.mHandle ) ) {
            return 0;
        }

        rhi::IBuffer *buffer{ core::checked_cast<rhi::IBuffer *>( mResources.at( handle.mHandle )->mResource.GetPtr() ) };

        MKT_ASSERT( buffer, "Invalid cast of resource to Buffer type" );

        return buffer->GetShaderDeviceAddress();
    }

}// namespace mikoto::graphics
