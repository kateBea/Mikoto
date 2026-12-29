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
#include <EASTL/sort.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Memory/HeapAllocator.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/FrameGraphTransients.hh>

namespace mikoto::renderer {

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

        if ( !description.mInitialData.IsEmpty() ) {
            MKT_THROW_INVALID_ARGUMENT( string::Format(
                "Transient texture '{}' cannot have initial data; its contents are discarded every frame.", description.mName ) );
        }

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
}// namespace mikoto::renderer
