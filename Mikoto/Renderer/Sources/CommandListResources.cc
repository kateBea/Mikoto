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

#include <limits>

#include <Renderer/Rhi/CommandListResources.hh>

namespace mikoto::renderer::rhi {

    static auto GetRangeEnd( core::u32 base, core::u32 count ) -> core::u64 {
        if ( count == std::numeric_limits<core::u32>::max() ) {
            return std::numeric_limits<core::u64>::max();
        }
        return core::u64{ base } + count;
    }

    static auto Covers( const TextureSubresourceSet& outer, const TextureSubresourceSet& inner ) -> bool {
        return outer.mBaseMipLevel <= inner.mBaseMipLevel &&
               outer.mBaseArraySlice <= inner.mBaseArraySlice &&
               GetRangeEnd( outer.mBaseMipLevel, outer.mNumMipLevels ) >= GetRangeEnd( inner.mBaseMipLevel, inner.mNumMipLevels ) &&
               GetRangeEnd( outer.mBaseArraySlice, outer.mNumArraySlices ) >= GetRangeEnd( inner.mBaseArraySlice, inner.mNumArraySlices );
    }

    static auto Overlaps( const TextureSubresourceSet& left, const TextureSubresourceSet& right ) -> bool {
        return left.mBaseMipLevel < GetRangeEnd( right.mBaseMipLevel, right.mNumMipLevels ) &&
               right.mBaseMipLevel < GetRangeEnd( left.mBaseMipLevel, left.mNumMipLevels ) &&
               left.mBaseArraySlice < GetRangeEnd( right.mBaseArraySlice, right.mNumArraySlices ) &&
               right.mBaseArraySlice < GetRangeEnd( left.mBaseArraySlice, left.mNumArraySlices );
    }

    auto CommandListResources::Reserve( core::usize count ) -> void {
        mResources.reserve( count );
    }

    auto CommandListResources::Retain( const DeviceObject* resource ) -> void {
        if ( !resource ) {
            return;
        }

        const auto [entry, inserted]{ mResources.try_emplace( resource ) };
        if ( inserted ) {
            entry->second.mResource = const_cast<DeviceObject*>( resource );
        }
    }

    auto CommandListResources::Record( const BarrierDescription& barriers ) -> void {
        for ( const auto& barrier: barriers.mBuffers ) {
            if ( !barrier.mBuffer ) {
                continue;
            }
            Retain( barrier.mBuffer );
            auto& record{ mResources.at( barrier.mBuffer ) };
            ResourceUsage next{
                .mStages = barrier.mStageAfter,
                .mAccess = barrier.mAccessAfter,
            };
            // Preserve outstanding readers when a later write needs to wait for
            // more than the most recently recorded shader/transfer stage.
            if ( record.mUsage &&
                 ( barrier.mRange.mByteOffset != 0 ||
                     ( barrier.mRange.mByteSize != 0 && barrier.mRange.mByteSize != ~core::u64{} ) ||
                     ( !( record.mUsage->mAccess & BarrierAccessFlagsBits::Writes ) && !( next.mAccess & BarrierAccessFlagsBits::Writes ) ) ) ) {
                next.mStages |= record.mUsage->mStages;
                next.mAccess |= record.mUsage->mAccess;
            }
            record.mUsage = next;
        }

        for ( const auto& barrier: barriers.mTextures ) {
            if ( !barrier.mTexture ) {
                continue;
            }
            Retain( barrier.mTexture );
            auto& record{ mResources.at( barrier.mTexture ) };
            ResourceUsage next{
                .mStages = barrier.mStageAfter,
                .mAccess = barrier.mAccessAfter,
                .mLayout = barrier.mLayoutAfter,
            };
            auto& uses{ record.mTextureUsages };
            for ( const auto& previous: uses ) {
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
            uses.push_back( RecordedTextureUsage{
                .mSubresources = barrier.mSubresourceSet,
                .mUsage = next,
            } );
        }
    }

    auto CommandListResources::Clear() -> void {
        // Backends call this only after the recording's GPU work has retired,
        // or when discarding an unsubmitted recording. Usage never lives on
        // DeviceObject and cannot advance merely because another list records.
        mResources.clear();
    }

    auto CommandListResources::GetUsage( const DeviceObject* resource ) const -> eastl::optional<ResourceUsage> {
        const auto found{ mResources.find( resource ) };
        if ( found == mResources.end() ) {
            return eastl::nullopt;
        }
        if ( !found->second.mTextureUsages.empty() ) {
            return GetTextureUsage( static_cast<const ITexture*>( resource ), kAllSubResources );
        }
        return found->second.mUsage;
    }

    auto CommandListResources::GetTextureUsage( const ITexture* texture, const TextureSubresourceSet& range ) const -> eastl::optional<ResourceUsage> {
        const auto found{ mResources.find( texture ) };
        if ( found == mResources.end() ) {
            return eastl::nullopt;
        }
        const auto& uses{ found->second.mTextureUsages };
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

    auto CommandListResources::GetSize() const -> core::usize {
        return mResources.size();
    }

}
