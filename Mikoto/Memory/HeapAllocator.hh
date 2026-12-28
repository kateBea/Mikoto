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

#ifndef MIKOTO_MEMORY_HEAP_ALLOCATOR_HH
#define MIKOTO_MEMORY_HEAP_ALLOCATOR_HH

#include <array>
#include <limits>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::memory {

    /** Where an allocation came from. */
    enum class AllocationKind : core::u32 {
        eEastl,
        eArray,
        eCount,
    };

    inline constexpr core::usize kAllocationKindCount{ static_cast<core::usize>( AllocationKind::eCount ) };
    inline constexpr core::usize kAllocationCategoryCapacity{ 256 };
    inline constexpr core::usize kAllocationCategoryNameCapacity{ 96 };
    inline constexpr std::array<core::usize, 8> kAllocationSizeLimits{
        64, 256, 1024, 4096, 16384, 65536, 1048576, std::numeric_limits<core::usize>::max(),
    };

    /** What the calling thread allocated and freed since it started. */
    struct ThreadAllocationStatistics {
        core::u64 mAllocatedBytes{};
        core::u64 mFreedBytes{};
        core::u64 mAllocations{};
        core::u64 mFrees{};
    };

    /** What is allocated now, and what was in total. */
    struct AllocationCounters {
        // In use now.
        core::u64 mLiveBytes{};
        core::u64 mLiveBackingBytes{};
        core::u64 mLiveAllocations{};

        // Since the start.
        core::u64 mAllocatedBytes{};
        core::u64 mFreedBytes{};
        core::u64 mAllocations{};
        core::u64 mFrees{};

        core::u64 mFailures{};
    };

    /** The counters of one category, such as meshes or audio. */
    struct AllocationCategoryStatistics {
        std::array<char, kAllocationCategoryNameCapacity> mName{};
        std::array<AllocationCounters, kAllocationKindCount> mKinds{};
    };

    /** Every counter of the engine's heap at one moment. */
    struct HeapStatistics {
        std::array<AllocationCounters, kAllocationKindCount> mKinds{};
        std::array<std::array<AllocationCounters, kAllocationSizeLimits.size()>, kAllocationKindCount> mSizes{};
        std::array<AllocationCategoryStatistics, kAllocationCategoryCapacity> mCategories{};
        core::usize mCategoryCount{};
        core::usize mTrackerBytes{};
        bool mEastlNamesEnabled{};
    };

    /**
     * CPU requested/backing bytes for Mikoto's EASTL and C++ array hooks only.
     * Scalar new, malloc, custom allocators and GPU/driver allocations are outside
     * this accounting. Backing bytes include our header/alignment padding, not
     * allocator heap slack or OS residency. No heap allocation is made here.
     * Shards are sampled individually: a live snapshot is observational; after
     * workers stop, totals and category/size breakdowns agree exactly.
     */
    auto GetHeapStatistics( HeapStatistics& statistics ) noexcept -> void;
    /**
     * Cumulative traffic on this calling thread. Frees may belong to allocations
     * created elsewhere; these are operation counts, not thread-owned live bytes.
     */
    MKT_NODISCARD auto GetThreadAllocationStatistics() noexcept -> ThreadAllocationStatistics;
    MKT_NODISCARD auto GetCurrentAllocationCategory() noexcept -> core::u32;

    /** Gives memory that is freed, but still kept for later allocations, back to the system. Takes a while: after large work. */
    auto ReturnFreeMemory() noexcept -> void;

    // Attribution follows allocation lifetime, not scope lifetime: a block freed
    // on another thread is charged back to its original category. Names are
    // copied into bounded process-lifetime storage, including temporary names.
    // A job of the task service counts to whoever started it. On other threads, open a scope inside.
    // Example: const memory::AllocationScope allocations{ "Assets/Models" };
    // Explicit scopes work in Release without changing EASTL's allocator ABI;
    // EASTL's built-in container names are additionally available in Debug.
    /** Counts what the current thread allocates to a category until the end of the scope. */
    class AllocationScope final : public core::INonCopyable, public core::INonMoveable {
    public:
        /** @param name "Area/Part", for example "Assets/Textures". The Stats panel sums up by area. */
        explicit AllocationScope( core::cstr name ) noexcept;

        /** Goes on with an owner of another thread ( GetCurrentAllocationCategory ); zero is none. */
        explicit AllocationScope( core::u32 category ) noexcept;

        ~AllocationScope();

    private:
        core::u32 mPreviousCategory{};
    };
}

/**
 * Matching cleanup if a named array constructor throws. Ordinary aligned,
 * sized and nothrow overloads are declared by <new> and share this heap family.
 */
auto operator delete[]( 
    void* memory, 
    const char* name, 
    int flags, unsigned debugFlags,
    const char* file, int line ) noexcept -> void;

auto operator delete[]( 
    void* memory, 
    std::size_t alignment, 
    std::size_t offset, const char* name, int flags,
    unsigned debugFlags, const char* file, int line ) noexcept -> void;

#endif// MIKOTO_MEMORY_HEAP_ALLOCATOR_HH
