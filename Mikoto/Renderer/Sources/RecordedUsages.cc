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

#include <EASTL/numeric_limits.h>

#include <Renderer/Rhi/RecordedUsages.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::renderer::rhi {
    using namespace mikoto::core;

    static auto GetRangeEnd( u32 base, u32 count ) -> u64 {
        if ( count == eastl::numeric_limits<u32>::max() ) {
            return eastl::numeric_limits<u64>::max();
        }
        return u64{ base } + count;
    }

    static auto Covers( const TextureSubresourceSet &outer, const TextureSubresourceSet &inner ) -> bool {
        return outer.mBaseMipLevel <= inner.mBaseMipLevel &&
               outer.mBaseArraySlice <= inner.mBaseArraySlice &&
               GetRangeEnd( outer.mBaseMipLevel, outer.mNumMipLevels ) >= GetRangeEnd( inner.mBaseMipLevel, inner.mNumMipLevels ) &&
               GetRangeEnd( outer.mBaseArraySlice, outer.mNumArraySlices ) >= GetRangeEnd( inner.mBaseArraySlice, inner.mNumArraySlices );
    }

    static auto Overlaps( const TextureSubresourceSet &left, const TextureSubresourceSet &right ) -> bool {
        return left.mBaseMipLevel < GetRangeEnd( right.mBaseMipLevel, right.mNumMipLevels ) &&
               right.mBaseMipLevel < GetRangeEnd( left.mBaseMipLevel, left.mNumMipLevels ) &&
               left.mBaseArraySlice < GetRangeEnd( right.mBaseArraySlice, right.mNumArraySlices ) &&
               right.mBaseArraySlice < GetRangeEnd( left.mBaseArraySlice, left.mNumArraySlices );
    }

    auto RecordedUsages::Reserve( usize count ) -> void {
        mEntries.reserve( count );
    }

    auto RecordedUsages::Record( const BarrierDescription &barriers ) -> void {
        for ( const auto &barrier: barriers.mBuffers ) {
            if ( !barrier.mBuffer ) {
                continue;
            }

            auto &record{ mEntries[barrier.mBuffer] };
            ResourceUsage next{
                .mStages = barrier.mStageAfter,
                .mAccess = barrier.mAccessAfter,
            };
            // Preserve outstanding readers when a later write needs to wait for
            // more than the most recently recorded shader/transfer stage.
            if ( record.mUsage &&
                 ( barrier.mRange.mByteOffset != 0 ||
                     ( barrier.mRange.mByteSize != 0 && barrier.mRange.mByteSize != ~u64{} ) ||
                     ( !( record.mUsage->mAccess & BarrierAccessFlagsBits::Writes ) && !( next.mAccess & BarrierAccessFlagsBits::Writes ) ) ) ) {
                next.mStages |= record.mUsage->mStages;
                next.mAccess |= record.mUsage->mAccess;
            }
            record.mUsage = next;
        }

        for ( const auto &barrier: barriers.mTextures ) {
            if ( !barrier.mTexture ) {
                continue;
            }

            auto &record{ mEntries[barrier.mTexture] };
            ResourceUsage next{
                .mStages = barrier.mStageAfter,
                .mAccess = barrier.mAccessAfter,
                .mLayout = barrier.mLayoutAfter,
            };
            auto &uses{ record.mTextureUsages };
            for ( const auto &previous: uses ) {
                if ( Overlaps( previous.mSubresources, barrier.mSubresourceSet ) &&
                     previous.mUsage.mLayout == next.mLayout &&
                     !( previous.mUsage.mAccess & BarrierAccessFlagsBits::Writes ) &&
                     !( next.mAccess & BarrierAccessFlagsBits::Writes ) ) {
                    next.mStages |= previous.mUsage.mStages;
                    next.mAccess |= previous.mUsage.mAccess;
                }
            }
            // Keep overlapping partial uses: changing one mip must not claim
            // that the remaining mips acquired its layout. A whole-range use
            // replaces covered records and bounds storage during long recordings.
            for ( auto entry{ uses.begin() }; entry != uses.end(); ) {
                if ( Covers( barrier.mSubresourceSet, entry->mSubresources ) ) {
                    entry = uses.erase( entry );
                }
                else {
                    ++entry;
                }
            }
            uses.push_back( TextureUsage{
                .mSubresources = barrier.mSubresourceSet,
                .mUsage = next,
            } );
        }
    }

    auto RecordedUsages::Clear() -> void {
        mEntries.clear();
    }

    auto RecordedUsages::GetUsage( const DeviceObject *resource ) const -> eastl::optional<ResourceUsage> {
        const auto found{ mEntries.find( resource ) };
        if ( found == mEntries.end() ) {
            return eastl::nullopt;
        }
        if ( !found->second.mTextureUsages.empty() ) {
            return GetTextureUsage( static_cast<const ITexture*>( resource ), kAllSubResources );
        }
        return found->second.mUsage;
    }

    auto RecordedUsages::GetTextureUsage( const ITexture *texture, const TextureSubresourceSet &range ) const -> eastl::optional<ResourceUsage> {
        const auto found{ mEntries.find( texture ) };
        if ( found == mEntries.end() ) {
            return eastl::nullopt;
        }
        const auto &uses{ found->second.mTextureUsages };
        for ( auto entry{ uses.rbegin() }; entry != uses.rend(); ++entry ) {
            if ( !Overlaps( entry->mSubresources, range ) ) {
                continue;
            }
            if ( Covers( entry->mSubresources, range ) ) {
                return entry->mUsage;
            }
            // A newer partial use overlaps the request. Returning an older
            // whole-texture layout here would silently invent a source layout.
            return eastl::nullopt;
        }
        return eastl::nullopt;
    }
}
