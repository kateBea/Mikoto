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

#include <Renderer/VirtualGeometry/RangeAllocator.hh>

namespace mikoto::renderer {

    using namespace core;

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
}// namespace mikoto::renderer
