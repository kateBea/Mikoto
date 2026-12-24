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

#ifndef MIKOTO_MEMORY_POOL_ALLOCATOR_HH
#define MIKOTO_MEMORY_POOL_ALLOCATOR_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>

#include <Memory/Allocator.hh>

namespace mikoto::memory {

    /**
     * Pool allocator:
     * Manages memory as a set of fixed-size blocks. Allocations return one block at a time.
     * Uses an intrusive free list where free blocks store the next pointer inside their own memory.
     * Allocation: O(1)
     * Free: O(1)
     * Reset: O(N)
     * No fragmentation, but only supports fixed-size allocations.
     * Ideal for frequently created/destroyed objects of uniform size.
     */
    class PoolAllocator final : public IAllocator {
    public:
        PoolAllocator(core::usize elementSize, core::usize elementCount, core::usize alignment);

        auto Free(const Allocation& allocation) -> void override;

        auto Reset() -> void override;

        MKT_NODISCARD auto Allocate(core::usize size, core::usize alignment) -> eastl::optional<Allocation> override;

        MKT_NODISCARD auto GetCapacity() const -> core::usize;
        MKT_NODISCARD auto GetElementSize() const -> core::usize;

    private:
        core::usize mElementSize{};
        core::usize mElementCount{};
        core::usize mAlignment{};

        void* mFreeList{}; // intrusive free list
    };
}

#endif// MIKOTO_MEMORY_POOL_ALLOCATOR_HH
