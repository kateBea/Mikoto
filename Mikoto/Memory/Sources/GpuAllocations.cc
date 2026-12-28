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


#include <cstring>
#include <mutex>

#include <EASTL/algorithm.h>

#include <ankerl/unordered_dense.h>

#include <Memory/GpuAllocations.hh>
#include <Memory/HeapAllocator.hh>

namespace mikoto::memory {

    struct GpuAllocationList {
        std::mutex mMutex{};
        core::u64 mLastID{};
        ankerl::unordered_dense::map<core::u64, GpuAllocation> mAllocations{};
    };

    // Never destroyed: devices may let go of their last buffers while static objects are.
    static auto GetList() -> GpuAllocationList & {
        static auto *list{ new GpuAllocationList{} };
        return *list;
    }

    static auto CopyName( const eastl::string_view name, GpuAllocation &allocation ) -> void {
        const auto length{ eastl::min( name.size(), kGpuAllocationNameCapacity - 1 ) };
        allocation.mName.fill( '\0' );
        std::memcpy( allocation.mName.data(), name.data() + ( name.size() - length ), length );
    }

    auto GpuAllocationRecord::Set( const eastl::string_view name, const core::u64 bytes ) -> void {
        GpuAllocation allocation{
            .mBytes = bytes,
            .mCategory = GetCurrentAllocationCategory(),
        };

        CopyName( name, allocation );

        auto &list{ GetList() };
        const std::scoped_lock lock{ list.mMutex };
        list.mAllocations.erase( mID );
        mID = ++list.mLastID;
        list.mAllocations.emplace( mID, allocation );
    }

    auto GpuAllocationRecord::SetName( const eastl::string_view name ) -> void {
        auto &list{ GetList() };
        const std::scoped_lock lock{ list.mMutex };

        if ( const auto entry{ list.mAllocations.find( mID ) }; entry != list.mAllocations.end() ) {
            CopyName( name, entry->second );
        }
    }

    auto GpuAllocationRecord::Clear() -> void {
        if ( mID == 0 ) {
            return;
        }

        auto &list{ GetList() };
        const std::scoped_lock lock{ list.mMutex };
        list.mAllocations.erase( mID );
        mID = 0;
    }

    GpuAllocationRecord::~GpuAllocationRecord() {
        Clear();
    }

    auto GetGpuAllocations() -> eastl::vector<GpuAllocation> {
        eastl::vector<GpuAllocation> allocations{};
        auto &list{ GetList() };
        const std::scoped_lock lock{ list.mMutex };
        allocations.reserve( list.mAllocations.size() );

        for ( const auto &[id, allocation]: list.mAllocations ) {
            allocations.push_back( allocation );
        }

        return allocations;
    }

}// namespace mikoto::memory
