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


#ifndef MIKOTO_DIAGNOSTICS_MEMORY_OWNERS_HH
#define MIKOTO_DIAGNOSTICS_MEMORY_OWNERS_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Memory/GpuAllocations.hh>
#include <Memory/MemoryProfiler.hh>

namespace mikoto::editor {

    /** Whose memory it is. */
    enum class MemoryPool : core::u8 {
        eMain,
        eGraphics,
        eCount,
    };

    /** What a part of the program holds in a pool. */
    struct MemoryOwner {
        eastl::string mName{};  /**< as in memory::AllocationScope; tells it apart from all others */
        eastl::string mTitle{}; /**< what to show */
        core::u64 mBytes{};
        core::u64 mBlocks{};
        core::float3 mColor{};
        bool mHasBlocks{ true }; /**< false for what the system reports without saying of how many pieces */

        eastl::vector<MemoryOwner> mParts{}; /**< largest first */
    };

    /** A single piece of memory. */
    struct MemoryBlock {
        eastl::string mName{};
        core::u64 mBytes{};
    };

    /** "1.24 GB", "96 MB", "12.5 KB". */
    MKT_NODISCARD auto FormatMemory( core::u64 bytes ) -> eastl::string;
    /** The same with a sign. */
    MKT_NODISCARD auto FormatMemoryChange( core::i64 bytes ) -> eastl::string;

    /**
     * Who holds the memory of the editor: every AllocationScope of the engine with what was allocated in it, the largest
     * first, for main memory and for the graphics card. What the process holds beyond that, in libraries and drivers, is
     * an owner of its own, so the sum is what the system says.
     */
    class MemoryOwners final {
    public:
        /** Two minutes. */
        static constexpr core::usize kHistoryLength{ 240 };
        static constexpr core::f64 kHistorySeconds{ 0.5 };

    public:
        /** Reads everything again. @param heap What main memory looks like now. */
        auto Update( const memory::MemorySnapshot &heap, core::f64 seconds ) -> void;
        auto ClearHistory() -> void;

        MKT_NODISCARD auto GetOwners( MemoryPool pool ) const -> eastl::span<const MemoryOwner>;
        MKT_NODISCARD auto Find( MemoryPool pool, eastl::string_view name ) const -> const MemoryOwner *;

        /** What the process holds. */
        MKT_NODISCARD auto GetUsedBytes( MemoryPool pool ) const -> core::u64;
        /** What there is in this computer; zero when unknown. */
        MKT_NODISCARD auto GetTotalBytes( MemoryPool pool ) const -> core::u64;

        /** Bytes of an owner over time, oldest first. All of the pool without a name. */
        MKT_NODISCARD auto GetHistory( MemoryPool pool, eastl::string_view name ) const -> eastl::vector<core::f32>;

        /** Its largest pieces. For main memory only while a capture knows them. */
        MKT_NODISCARD auto GetLargestBlocks( MemoryPool pool, const MemoryOwner &owner, core::usize count ) const -> eastl::vector<MemoryBlock>;

        // Comparing.

        auto StartComparing() -> void;
        auto StopComparing() -> void;
        MKT_NODISCARD auto IsComparing() const -> bool;

        /** How much more an owner holds than when the comparison started. */
        MKT_NODISCARD auto GetChange( MemoryPool pool, const MemoryOwner &owner ) const -> core::i64;

    private:
        // [Internal types]
        using Sizes = ankerl::unordered_dense::map<eastl::string, core::u64>;

        struct Pool {
            eastl::vector<MemoryOwner> mOwners{};
            core::u64 mUsedBytes{};
            core::u64 mTotalBytes{};

            Sizes mBaseline{};
            ankerl::unordered_dense::map<eastl::string, eastl::array<core::f32, kHistoryLength>> mHistory{};
        };

    private:
        // [Internal usage]
        MKT_NODISCARD auto GetPool( MemoryPool pool ) const -> const Pool &;
        auto ReadMainMemory( const memory::MemorySnapshot &snapshot ) -> void;
        auto ReadGraphicsMemory( const memory::MemorySnapshot &snapshot ) -> void;
        auto Finish( MemoryPool pool, eastl::string_view restName, core::u64 processBytes ) -> void;
        auto Record() -> void;

    private:
        eastl::array<Pool, static_cast<core::usize>( MemoryPool::eCount )> mPools{};

        eastl::vector<memory::GpuAllocation> mGpuAllocations{};
        eastl::vector<eastl::string> mCategories{}; /**< names by memory::GetCurrentAllocationCategory */

        core::f64 mRecordTime{};
        core::usize mHistoryNext{};
        core::usize mHistoryCount{};
        bool mIsComparing{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_DIAGNOSTICS_MEMORY_OWNERS_HH
