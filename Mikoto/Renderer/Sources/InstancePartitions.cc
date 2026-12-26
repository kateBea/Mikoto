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
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/InstancePartitions.hh>

namespace mikoto::renderer {

    using namespace core;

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
}// namespace mikoto::renderer
