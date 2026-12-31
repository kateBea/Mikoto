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

#ifndef MIKOTO_MEMORY_MEMORY_PROFILER_HH
#define MIKOTO_MEMORY_MEMORY_PROFILER_HH

#include <array>
#include <filesystem>
#include <optional>
#include <source_location>
#include <span>

#include <EASTL/string_view.h>

#include <Memory/HeapAllocator.hh>

namespace mikoto::memory {

    inline constexpr core::usize kMemoryNameCapacity{ 128 };
    inline constexpr core::usize kMemoryPhaseCapacity{ 32 };
    inline constexpr core::usize kMemoryScopeCapacity{ 4096 };
    inline constexpr core::usize kMemorySampleCapacity{ 512 };
    inline constexpr core::u32 kAllMemoryCategories{ ~core::u32{} };

    /** The operating system's numbers for this process. */
    struct ProcessMemoryStatistics {
        core::u64 mPrivateBytes{};

        // The part of the private bytes that is in RAM; zero where the system doesn't tell.
        core::u64 mPrivateResidentBytes{};
        core::u64 mResidentBytes{};
        core::u64 mPeakPrivateBytes{};
        core::u64 mPeakResidentBytes{};
        bool mAvailable{};
    };

    /** The heap and the process at one moment. */
    struct MemorySnapshot {
        core::u64 mTimestampNs{};
        ProcessMemoryStatistics mProcess{};
        HeapStatistics mHeap{};
    };

    /** How counters changed between two snapshots. Negative when less is in use. */
    struct MemoryCountersDifference {
        // In use.
        core::i64 mLiveBytes{};
        core::i64 mBackingBytes{};
        core::i64 mLiveAllocations{};

        // Traffic between the snapshots.
        core::i64 mAllocatedBytes{};
        core::i64 mFreedBytes{};
        core::i64 mAllocations{};
        core::i64 mFrees{};
    };

    /** How the heap and the process changed between two snapshots. */
    struct MemorySnapshotDifference {
        core::i64 mPrivateBytes{};
        core::i64 mResidentBytes{};
        std::array<MemoryCountersDifference, kAllocationKindCount> mKinds{};
        bool mProcessAvailable{};
    };

    /** What a capture records, and how much room it gets. */
    struct MemoryCaptureOptions {
        /**
         * Storage is bounded and allocated with the CRT, outside our allocation
         * hooks. Overflow is reported, never hidden by growing the capture.
         */
        core::u32 mEventCapacity{ 65536 };
        core::u32 mLiveCapacity{ 65536 };
        bool mCaptureAllocations{ true };
        bool mSampleProcessScopes{};
    };

    /** An allocation that a capture saw and that wasn't freed yet. */
    struct MemoryAllocation {
        core::u64 mId{};
        core::u64 mAddress{};

        core::u64 mRequestedBytes{};
        core::u64 mBackingBytes{};

        // When, where and what for.
        core::u64 mTimestampNs{};
        core::u64 mThread{};
        core::u32 mCategory{};
        AllocationKind mKind{};
    };

    /** What an event did. */
    enum class MemoryAllocationOperation : core::u32 {
        eAllocate,
        eFree,
    };

    /** An allocation or a free, in the order they happened. */
    struct MemoryAllocationEvent {
        MemoryAllocation mAllocation{};
        core::u64 mTimestampNs{};
        core::u64 mThread{};
        MemoryAllocationOperation mOperation{};
    };

    /** What happened in memory while a named scope ran. */
    struct MemoryScopeRecord {
        std::array<char, kMemoryNameCapacity> mName{};
        std::array<char, kMemoryPhaseCapacity> mPhase{};

        // When and where it ran.
        core::u64 mStartedNs{};
        core::u64 mDurationNs{};
        core::u64 mThread{};
        core::u32 mCategory{};

        // What the scope's own thread allocated.
        core::u64 mThreadAllocatedBytes{};
        core::u64 mThreadFreedBytes{};

        // What the process gained meanwhile.
        core::i64 mPrivateBytes{};
        core::i64 mResidentBytes{};

        bool mProcessSampled{};
        bool mConcurrent{};
        bool mFailed{};
    };

    /** One point of the memory graph over time. */
    struct MemorySample {
        core::u64 mTimestampNs{};

        // The process, as the system reports it.
        core::u64 mPrivateBytes{};
        core::u64 mResidentBytes{};

        // The engine's own allocations.
        core::u64 mTrackedBytes{};
        core::u64 mTrackedBackingBytes{};
        core::u64 mLiveAllocations{};

        bool mProcessAvailable{};
    };

    /** How much a capture recorded, and how much it had to drop. */
    struct MemoryCaptureStatistics {
        // The capture.
        std::array<char, kMemoryNameCapacity> mName{};
        core::u64 mGeneration{};
        core::u64 mStartedNs{};
        core::u64 mStoppedNs{};

        // What was recorded, and what did not fit.
        core::u64 mAllocationEvents{};
        core::u64 mOverwrittenEvents{};
        core::u64 mScopeRecords{};
        core::u64 mOverwrittenScopes{};

        // In use when it stopped.
        core::u64 mLiveAllocations{};
        core::u64 mLiveBytes{};
        core::u64 mLiveTrackingOverflow{};

        // Records left out.
        core::u64 mUnmatchedFrees{};
        core::u64 mIncompleteScopes{};

        // Size of the capture's own memory.
        core::u64 mStorageBytes{};
        core::u32 mEventCapacity{};
        core::u32 mLiveCapacity{};
        core::u32 mSampleCount{};

        bool mCapturing{};
    };

    /** Which of the captured allocations to list. */
    struct MemoryAllocationQuery {
        core::usize mOffset{};
        core::u32 mCategory{ kAllMemoryCategories };
        AllocationKind mKind{};
        bool mFilterKind{};
    };

    /** How many allocations matched, and how many fitted into the caller's buffer. */
    struct MemoryQueryResult {
        core::usize mTotal{};
        core::usize mWritten{};
    };

    /**
     * General CPU profiler, independent of renderer lifetime and graphics API.
     * Tags retain allocation ownership after their scope ends; capture records
     * describe observed lifetimes since capture started, not every process heap.
     * LLM tags/overhead: https://dev.epicgames.com/documentation/en-us/unreal-engine/using-the-low-level-memory-tracker-in-unreal-engine
     * Monitors: https://docs.godotengine.org/en/stable/classes/class_performance.html
     */
    class MemoryProfiler final {
    public:
        /** Adds a point to the memory graph of a running capture. */
        static auto Sample() -> void;
        static auto StopCapture() -> void;

        /** Throws away the last capture. False while one runs. */
        MKT_NODISCARD static auto ClearCapture() -> bool;

        /** Begins to record. False when a capture already runs or there is no room for it. */
        MKT_NODISCARD static auto StartCapture( eastl::string_view name, const MemoryCaptureOptions &options = {} ) -> bool;

        /**
         * Application preference for automatic zones, normally loaded from TOML.
         * Explicit/manual captures remain independent of this preference.
         */
        static auto SetAutomaticCaptureEnabled( bool enabled ) noexcept -> void;

        MKT_NODISCARD static auto IsCapturing() noexcept -> bool;
        static auto GetSnapshot( MemorySnapshot &snapshot ) noexcept -> void;
        MKT_NODISCARD static auto IsAutomaticCaptureEnabled() noexcept -> bool;
        MKT_NODISCARD static auto GetCaptureStatistics() -> MemoryCaptureStatistics;
        MKT_NODISCARD static auto GetDifference( const MemorySnapshot &before, const MemorySnapshot &after ) -> MemorySnapshotDifference;
        MKT_NODISCARD static auto GetCountersDifference( const AllocationCounters &before, const AllocationCounters &after ) -> MemoryCountersDifference;

        /**
         * Copy into caller-owned spans; getters neither allocate nor consume.
         * Events/scopes return the newest window in chronological order.
         */
        MKT_NODISCARD static auto GetLiveAllocations( std::span<MemoryAllocation> output, const MemoryAllocationQuery &query = {} ) -> MemoryQueryResult;
        MKT_NODISCARD static auto GetAllocationEvents( std::span<MemoryAllocationEvent> output ) -> core::usize;
        MKT_NODISCARD static auto GetScopes( std::span<MemoryScopeRecord> output ) -> core::usize;
        MKT_NODISCARD static auto GetSamples( std::span<MemorySample> output ) -> core::usize;
        MKT_NODISCARD static auto ExportCaptureJSON( const std::filesystem::path &destination ) -> bool;
        MKT_NODISCARD static auto ExportSnapshotCSV( const std::filesystem::path &destination, const MemorySnapshot &snapshot ) -> bool;
        static auto DumpCaptureLog() -> void;

        /**
         * Allocator bridge: call after tracker locks are released and before a
         * freed address can be reused. These notifications never allocate.
         */
        static auto RecordAllocation( void *address, core::usize requested, core::usize backing, core::u32 category, AllocationKind kind ) noexcept -> void;
        static auto RecordFree( void *address, core::usize requested, core::usize backing, core::u32 category, AllocationKind kind ) noexcept -> void;
    };

    /**
     * A scoped capture joins another automatic capture, or leaves a manually
     * started capture running. Only the final automatic owner stops it.
     */
    class MemoryCapture final : public core::INonCopyable, public core::INonMoveable {
    public:
        explicit MemoryCapture( eastl::string_view name, bool enabled = true, bool logOnStop = false, bool sampleProcessScopes = false );

        ~MemoryCapture();

    private:
        core::u64 mGeneration{};
        bool mLease{};
        bool mLogOnStop{};
    };

    /** Records what a scope does to memory while a capture runs. */
    class MemoryScope final : public core::INonCopyable, public core::INonMoveable {
    public:
        explicit MemoryScope( core::cstr phase = "scope", eastl::string_view name = {}, bool concurrent = false,
            std::source_location source = std::source_location::current() );

        ~MemoryScope();

    private:
        MemoryScopeRecord mRecord{};

        // State when the scope began.
        ProcessMemoryStatistics mProcessBefore{};
        ThreadAllocationStatistics mThreadBefore{};

        std::optional<AllocationScope> mTagScope{};

        core::u64 mGeneration{};
        int mUncaughtExceptions{};
        bool mEnabled{};
    };

    /**
     * One zone starts a capture when needed, or joins an existing one without
     * replacing its data. Manual captures keep their application-owned lifetime.
     */
    class MemoryCaptureZone final : public core::INonCopyable, public core::INonMoveable {
    public:
        explicit MemoryCaptureZone( core::cstr phase = "scope", eastl::string_view name = {}, bool concurrent = false,
            std::source_location source = std::source_location::current() );

        ~MemoryCaptureZone();

    private:
        // Reverse member destruction publishes the scope before the final
        // automatic capture owner stops recording and writes the report.
        MemoryCapture mCapture;
        MemoryScope mScope;
    };

}// namespace mikoto::memory

// Starts a scoped capture with one declaration when automatic profiling is enabled.
// The final automatic zone stops/logs it; nested zones share it. Existing manual
// captures remain running. Names default to the calling function; optional
// arguments are phase, name and concurrent. Process deltas include other threads.
// Sampling, capture setup and logging make this opt-in diagnostic instrumentation.
#define MKT_SCOPED_PROFILE_MEMORY( ... ) \
    const ::mikoto::memory::MemoryCaptureZone MIKOTO_CONCAT( memoryProfileZone, __COUNTER__ ){ __VA_ARGS__ }

#endif// MIKOTO_MEMORY_MEMORY_PROFILER_HH
