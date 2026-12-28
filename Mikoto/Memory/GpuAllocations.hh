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


#ifndef MIKOTO_MEMORY_GPU_ALLOCATIONS_HH
#define MIKOTO_MEMORY_GPU_ALLOCATIONS_HH

#include <array>

#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::memory {

    inline constexpr core::usize kGpuAllocationNameCapacity{ 64 };

    /** A piece of the graphics card's memory that is in use. */
    struct GpuAllocation {
        std::array<char, kGpuAllocationNameCapacity> mName{};
        core::u64 mBytes{};
        core::u32 mCategory{}; /**< whose AllocationScope was open when it was made; an index of HeapStatistics::mCategories */
    };

    /**
     * Keeps a piece of the graphics card's memory listed for as long as this lives. Buffers and textures hold one.
     * Safe on every thread.
     */
    class GpuAllocationRecord final : public core::INonCopyable, public core::INonMoveable {
    public:
        GpuAllocationRecord() = default;

        /** Lists the memory for the current owner. What was listed before is taken off. */
        auto Set( eastl::string_view name, core::u64 bytes ) -> void;
        auto Clear() -> void;

        /** Renames what is listed; nothing else changes. Of a long name the end stays: it tells files apart. */
        auto SetName( eastl::string_view name ) -> void;

        ~GpuAllocationRecord();

    private:
        core::u64 mID{};
    };

    /** Everything that is listed now, in no order. */
    MKT_NODISCARD auto GetGpuAllocations() -> eastl::vector<GpuAllocation>;

}// namespace mikoto::memory

#endif// MIKOTO_MEMORY_GPU_ALLOCATIONS_HH
