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

#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/SystemStats.hh>

#include <Diagnostics/MemoryOwners.hh>

#include <Math/Math.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr f64 kKilobyte{ 1024.0 };
    static constexpr f64 kMegabyte{ kKilobyte * 1024.0 };
    static constexpr f64 kGigabyte{ kMegabyte * 1024.0 };

    // Owners that no scope names.
    static constexpr eastl::string_view kUnnamed{ "?" };
    static constexpr eastl::string_view kRest{ "" };

    static constexpr usize kMostLiveBlocks{ 65536 };

    // An owner keeps its color, however the list is sorted. Those that aren't here are grey.
    struct OwnerColor {
        eastl::string_view mName{};
        float3 mColor{};
    };

    static constexpr float3 kGrey{ 0.60f, 0.60f, 0.60f };
    static constexpr float3 kDarkGrey{ 0.43f, 0.43f, 0.43f };
    static constexpr float3 kBlue{ 0.20f, 0.55f, 0.93f };
    static constexpr float3 kOrange{ 0.91f, 0.40f, 0.14f };
    static constexpr float3 kTeal{ 0.0f, 0.66f, 0.53f };
    static constexpr float3 kAmber{ 0.82f, 0.56f, 0.02f };
    static constexpr float3 kPink{ 0.89f, 0.30f, 0.55f };
    static constexpr float3 kViolet{ 0.58f, 0.45f, 0.90f };
    static constexpr float3 kGreen{ 0.44f, 0.66f, 0.22f };

    static constexpr OwnerColor kColors[]{
        // Main memory, by area.
        { "Assets", kBlue },
        { "Renderer", kOrange },
        { "Physics", kTeal },
        { "Scene", kAmber },
        { "Editor", kPink },
        { "Engine", kViolet },
        { "Scripts", kGreen },
        // The graphics card, by part.
        { "Textures", kBlue },
        { "Clusters", kOrange },
        { "Ray tracing", kTeal },
        { "Meshes", kAmber },
        { "Models", kPink },
        { "Render targets", kViolet },
        { "Views", kGreen },
    };

    MKT_NODISCARD static auto GetOwnerColor( const eastl::string_view title ) -> float3 {
        const auto *found{ eastl::find_if( eastl::begin( kColors ), eastl::end( kColors ), [&]( const OwnerColor &color ) { return color.mName == title; } ) };
        return found == eastl::end( kColors ) ? kGrey : found->mColor;
    }

    auto FormatMemory( const u64 bytes ) -> eastl::string {
        const auto size{ static_cast<f64>( bytes ) };

        if ( size >= kGigabyte ) {
            return string::Format( "{:.2f} GB", size / kGigabyte );
        }

        if ( size >= kMegabyte ) {
            const auto megabytes{ size / kMegabyte };
            return megabytes >= 100.0 ? string::Format( "{:.0f} MB", megabytes ) : string::Format( "{:.1f} MB", megabytes );
        }

        return size >= kKilobyte ? string::Format( "{:.1f} KB", size / kKilobyte ) : string::Format( "{} B", bytes );
    }

    auto FormatMemoryChange( const i64 bytes ) -> eastl::string {
        const auto size{ FormatMemory( static_cast<u64>( bytes < 0 ? -bytes : bytes ) ) };
        return ( bytes < 0 ? "-" : "+" ) + size;
    }

    // Adds to an owner, which is made when it is new.
    static auto Add( eastl::vector<MemoryOwner> &owners, const eastl::string_view name, const eastl::string_view title, const u64 bytes, const u64 blocks ) -> MemoryOwner & {
        auto *found{ eastl::find_if( owners.begin(), owners.end(), [&]( const MemoryOwner &owner ) { return name == owner.mName; } ) };

        if ( found == owners.end() ) {
            owners.push_back( MemoryOwner{
                .mName = eastl::string{ name },
                .mTitle = eastl::string{ title },
                .mColor = GetOwnerColor( title ),
            } );
            found = &owners.back();
        }

        found->mBytes += bytes;
        found->mBlocks += blocks;
        return *found;
    }

    static auto SortBySize( eastl::vector<MemoryOwner> &owners ) -> void {
        eastl::sort( owners.begin(), owners.end(), []( const MemoryOwner &left, const MemoryOwner &right ) { return left.mBytes > right.mBytes; } );

        for ( auto &owner: owners ) {
            SortBySize( owner.mParts );
        }
    }

    auto MemoryOwners::GetPool( const MemoryPool pool ) const -> const Pool & {
        return mPools[static_cast<usize>( pool )];
    }

    auto MemoryOwners::GetOwners( const MemoryPool pool ) const -> eastl::span<const MemoryOwner> {
        return GetPool( pool ).mOwners;
    }

    auto MemoryOwners::GetUsedBytes( const MemoryPool pool ) const -> u64 {
        return GetPool( pool ).mUsedBytes;
    }

    auto MemoryOwners::GetTotalBytes( const MemoryPool pool ) const -> u64 {
        return GetPool( pool ).mTotalBytes;
    }

    auto MemoryOwners::Find( const MemoryPool pool, const eastl::string_view name ) const -> const MemoryOwner * {
        for ( const auto &owner: GetPool( pool ).mOwners ) {
            if ( name == owner.mName ) {
                return &owner;
            }

            for ( const auto &part: owner.mParts ) {
                if ( name == part.mName ) {
                    return &part;
                }
            }
        }

        return nullptr;
    }

    // =================================================
    // Reading

    auto MemoryOwners::Update( const memory::MemorySnapshot &heap, const f64 seconds ) -> void {
        MKT_BEGIN_PROFILER();

        mCategories.resize( heap.mHeap.mCategoryCount );

        for ( usize index{}; index < mCategories.size(); ++index ) {
            mCategories[index] = heap.mHeap.mCategories[index].mName.data();
        }

        ReadMainMemory( heap );
        ReadGraphicsMemory( heap );

        if ( mHistoryCount == 0 || seconds - mRecordTime >= kHistorySeconds ) {
            mRecordTime = seconds;
            Record();
        }
    }

    auto MemoryOwners::ReadMainMemory( const memory::MemorySnapshot &snapshot ) -> void {
        auto &pool{ mPools[static_cast<usize>( MemoryPool::eMain )] };
        pool.mOwners.clear();
        pool.mTotalBytes = static_cast<u64>( SystemStats::Get()->GetTotalRam() );

        for ( usize index{}; index < mCategories.size(); ++index ) {
            u64 bytes{};
            u64 blocks{};

            for ( const auto &counters: snapshot.mHeap.mCategories[index].mKinds ) {
                bytes += counters.mLiveBackingBytes;
                blocks += counters.mLiveAllocations;
            }

            if ( blocks == 0 ) {
                continue;
            }

            const eastl::string_view name{ mCategories[index] };
            const auto separator{ name.find( '/' ) };

            // Names of single containers, which debug builds have, and what has none.
            if ( separator == eastl::string_view::npos ) {
                auto &unnamed{ Add( pool.mOwners, kUnnamed, MKT_LOC( "memory_unnamed" ), bytes, blocks ) };
                Add( unnamed.mParts, name, name, bytes, blocks );
                continue;
            }

            const auto area{ name.substr( 0, separator ) };
            auto &owner{ Add( pool.mOwners, area, area, bytes, blocks ) };
            Add( owner.mParts, name, name.substr( separator + 1 ), bytes, blocks ).mColor = owner.mColor;
        }

        Finish( MemoryPool::eMain, MKT_LOC( "memory_rest_main" ), snapshot.mProcess.mAvailable ? snapshot.mProcess.mPrivateBytes : 0 );
    }

    auto MemoryOwners::ReadGraphicsMemory( const memory::MemorySnapshot & ) -> void {
        auto &pool{ mPools[static_cast<usize>( MemoryPool::eGraphics )] };
        pool.mOwners.clear();
        pool.mTotalBytes = 0;
        mGpuAllocations = memory::GetGpuAllocations();

        // Most of it belongs to the renderer, so the parts say more here than the areas.
        for ( const auto &allocation: mGpuAllocations ) {
            const eastl::string_view name{ allocation.mCategory < mCategories.size() ? eastl::string_view{ mCategories[allocation.mCategory] } : eastl::string_view{} };
            const auto separator{ name.find( '/' ) };

            if ( separator == eastl::string_view::npos ) {
                Add( pool.mOwners, kUnnamed, MKT_LOC( "memory_unnamed" ), allocation.mBytes, 1 );
            } else {
                Add( pool.mOwners, name, name.substr( separator + 1 ), allocation.mBytes, 1 );
            }
        }

        u64 processBytes{};

        if ( const auto *device{ renderer::RenderSystem::Get()->GetGpuDevice() } ) {
            const auto process{ device->GetProcessMemoryUsage() };
            processBytes = process.mAvailable ? process.mLocalBytes : device->GetMemoryUsage();
            pool.mTotalBytes = device->GetMemoryTotal();
        }

        Finish( MemoryPool::eGraphics, MKT_LOC( "memory_rest_graphics" ), processBytes );
    }

    // Adds what the system counts beyond the owners.
    auto MemoryOwners::Finish( const MemoryPool pool, const eastl::string_view restName, const u64 processBytes ) -> void {
        auto &target{ mPools[static_cast<usize>( pool )] };
        u64 owned{};

        for ( const auto &owner: target.mOwners ) {
            owned += owner.mBytes;
        }

        SortBySize( target.mOwners );
        target.mUsedBytes = eastl::max( owned, processBytes );

        if ( processBytes > owned ) {
            target.mOwners.push_back( MemoryOwner{
                .mName = eastl::string{ kRest },
                .mTitle = eastl::string{ restName },
                .mBytes = processBytes - owned,
                .mColor = kDarkGrey,
                .mHasBlocks = false,
            } );
        }
    }

    auto MemoryOwners::GetLargestBlocks( const MemoryPool pool, const MemoryOwner &owner, const usize count ) const -> eastl::vector<MemoryBlock> {
        eastl::vector<MemoryBlock> blocks{};

        // Whether a category is this owner or one of its parts.
        const auto isOwned{ [&]( const u32 category ) {
            if ( category >= mCategories.size() || !owner.mHasBlocks ) {
                return false;
            }

            const eastl::string_view name{ mCategories[category] };

            if ( kUnnamed == owner.mName ) {
                return name.find( '/' ) == eastl::string_view::npos;
            }

            return name == owner.mName || ( name.starts_with( owner.mName ) && name[owner.mName.size()] == '/' );
        } };

        if ( pool == MemoryPool::eGraphics ) {
            for ( const auto &allocation: mGpuAllocations ) {
                if ( isOwned( allocation.mCategory ) ) {
                    blocks.push_back( MemoryBlock{ .mName = allocation.mName.data(), .mBytes = allocation.mBytes } );
                }
            }
        } else {
            eastl::vector<memory::MemoryAllocation> live( kMostLiveBlocks );
            live.resize( memory::MemoryProfiler::GetLiveAllocations( { live.data(), live.size() } ).mWritten );

            for ( const auto &allocation: live ) {
                if ( isOwned( allocation.mCategory ) ) {
                    blocks.push_back( MemoryBlock{ .mName = string::Format( "0x{:x}", allocation.mAddress ), .mBytes = allocation.mBackingBytes } );
                }
            }
        }

        const auto shown{ eastl::min( count, blocks.size() ) };
        eastl::partial_sort( blocks.begin(), blocks.begin() + shown, blocks.end(),
            []( const MemoryBlock &left, const MemoryBlock &right ) { return left.mBytes > right.mBytes; } );
        blocks.resize( shown );
        return blocks;
    }

    // =================================================
    // History

    auto MemoryOwners::Record() -> void {
        for ( auto &pool: mPools ) {
            // Who holds nothing any more goes down to zero.
            for ( auto &[name, values]: pool.mHistory ) {
                values[mHistoryNext] = 0.0f;
            }

            const auto record{ [&]( const eastl::string &name, const u64 bytes ) {
                pool.mHistory[name][mHistoryNext] = static_cast<f32>( static_cast<f64>( bytes ) / kMegabyte );
            } };

            // All of the pool, under a name that no scope has.
            record( "/", pool.mUsedBytes );

            for ( const auto &owner: pool.mOwners ) {
                record( owner.mName, owner.mBytes );

                for ( const auto &part: owner.mParts ) {
                    record( part.mName, part.mBytes );
                }
            }
        }

        mHistoryNext = ( mHistoryNext + 1 ) % kHistoryLength;
        mHistoryCount = eastl::min( mHistoryCount + 1, kHistoryLength );
    }

    auto MemoryOwners::ClearHistory() -> void {
        for ( auto &pool: mPools ) {
            pool.mHistory.clear();
        }

        mHistoryNext = 0;
        mHistoryCount = 0;
    }

    auto MemoryOwners::GetHistory( const MemoryPool pool, const eastl::string_view name ) const -> eastl::vector<f32> {
        const auto &history{ GetPool( pool ).mHistory };
        const auto found{ history.find( eastl::string{ name } ) };
        eastl::vector<f32> values{};

        if ( found == history.end() ) {
            return values;
        }

        for ( usize index{}; index < mHistoryCount; ++index ) {
            values.push_back( found->second[( mHistoryNext + kHistoryLength - mHistoryCount + index ) % kHistoryLength] );
        }

        return values;
    }

    // =================================================
    // Comparing

    auto MemoryOwners::StartComparing() -> void {
        for ( auto &pool: mPools ) {
            pool.mBaseline.clear();

            for ( const auto &owner: pool.mOwners ) {
                pool.mBaseline[owner.mName] = owner.mBytes;

                for ( const auto &part: owner.mParts ) {
                    pool.mBaseline[part.mName] = part.mBytes;
                }
            }
        }

        mIsComparing = true;
    }

    auto MemoryOwners::StopComparing() -> void {
        mIsComparing = false;
    }

    auto MemoryOwners::IsComparing() const -> bool {
        return mIsComparing;
    }

    auto MemoryOwners::GetChange( const MemoryPool pool, const MemoryOwner &owner ) const -> i64 {
        const auto &baseline{ GetPool( pool ).mBaseline };
        const auto found{ baseline.find( owner.mName ) };
        return static_cast<i64>( owner.mBytes ) - static_cast<i64>( found == baseline.end() ? 0 : found->second );
    }

}// namespace mikoto::editor
