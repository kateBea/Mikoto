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

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>

#include <Logging/Logger.hh>
#include <Memory/MemoryProfiler.hh>
#include <Platform/Windows/Windows.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <psapi.h>
#endif

namespace mikoto::memory {

    static constexpr core::u32 kInvalidLiveSlot{ ~core::u32{} };
    static constexpr core::u32 kMaximumCaptureEntries{ 1u << 20 };
    static constexpr core::f64 kBytesPerMiB{ 1024.0 * 1024.0 };
    static constexpr core::f64 kNanosecondsPerMillisecond{ 1000000.0 };
    static constinit std::atomic<bool> sRecording{};
    static constinit std::atomic<bool> sAutomaticCaptureEnabled{};

    struct LiveSlot {
        MemoryAllocation mAllocation{};
        core::u32 mNext{ kInvalidLiveSlot };
        bool mUsed{};
    };

    struct MemoryProfilerState {
        std::mutex mMutex{};
        MemoryCaptureStatistics mStatistics{};
        MemoryCaptureOptions mOptions{};
        MemorySnapshot mStart{};
        MemorySnapshot mEnd{};
        MemoryAllocationEvent *mEvents{};
        LiveSlot *mLive{};
        core::u32 *mBuckets{};
        MemoryScopeRecord *mScopes{};
        MemorySample *mSamples{};
        core::u64 mNextAllocation{};
        core::u64 mSamplesWritten{};
        core::u64 mOpenScopes{};
        core::u32 mFreeSlot{ kInvalidLiveSlot };
        core::u32 mAutomaticUsers{};

        ~MemoryProfilerState();
        auto ReleaseStorage() -> void;
    };

    static auto DumpCaptureLog( const MemoryProfilerState &state ) -> void;

    auto MemoryProfilerState::ReleaseStorage() -> void {
        std::free( mEvents );
        std::free( mLive );
        std::free( mBuckets );
        std::free( mScopes );
        std::free( mSamples );
        mEvents = nullptr;
        mLive = nullptr;
        mBuckets = nullptr;
        mScopes = nullptr;
        mSamples = nullptr;
    }

    MemoryProfilerState::~MemoryProfilerState() {
        // Allocation hooks can run during static destruction. They must return
        // before touching this state once its mutex/storage have been destroyed.
        sRecording.store( false, std::memory_order_release );
        ReleaseStorage();
    }

    MKT_NODISCARD static auto GetProfilerState() -> MemoryProfilerState & {
        static MemoryProfilerState state{};
        return state;
    }

    MKT_NODISCARD static auto GetTimestampNs() noexcept -> core::u64 {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch() ).count();
    }

    MKT_NODISCARD static auto GetThread() noexcept -> core::u64 {
        return std::hash<std::thread::id>{}( std::this_thread::get_id() );
    }

    static auto CopyName( std::span<char> target, eastl::string_view text ) -> void {
        const auto size{ std::min( text.size(), target.size() - 1 ) };
        if ( size != 0 ) {
            std::memcpy( target.data(), text.data(), size );
        }
        target[size] = '\0';
    }

    MKT_NODISCARD static auto GetSignedDifference( core::u64 before, core::u64 after ) -> core::i64 {
        return core::as<core::i64>( after ) - core::as<core::i64>( before );
    }

    MKT_NODISCARD static auto GetProcessStatistics() noexcept -> ProcessMemoryStatistics {
        ProcessMemoryStatistics result{};
#if defined( MIKOTO_PLATFORM_WINDOWS )
        // Private commit matches VS's process-memory graph; working set is a
        // separate residency metric. The peak counters cover the process's
        // lifetime, not an individual scope/capture.
        // https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex2
        PROCESS_MEMORY_COUNTERS_EX2 counters{};
        const auto read{ [&counters]( const DWORD size ) -> bool {
            counters.cb = size;
            return GetProcessMemoryInfo( GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>( &counters ), size ) != 0;
        } };

        // Before Windows 10 22H2 there is only the first part of the structure.
        if ( read( sizeof( PROCESS_MEMORY_COUNTERS_EX2 ) ) || read( sizeof( PROCESS_MEMORY_COUNTERS_EX ) ) ) {
            result.mPrivateBytes = counters.PrivateUsage;
            result.mPrivateResidentBytes = counters.PrivateWorkingSetSize;
            result.mResidentBytes = counters.WorkingSetSize;
            result.mPeakPrivateBytes = counters.PeakPagefileUsage;
            result.mPeakResidentBytes = counters.PeakWorkingSetSize;
            result.mAvailable = true;
        }
#elif defined( MIKOTO_PLATFORM_LINUX )
        // What belongs to this process alone is its anonymous memory, in RAM or swapped out. Linux keeps
        // no peak of it.
        // https://man7.org/linux/man-pages/man5/proc_pid_status.5.html
        static constexpr core::u64 kBytesPerKilobyte{ 1024 };
        static constexpr core::usize kLineCapacity{ 256 };

        if ( auto *file{ std::fopen( "/proc/self/status", "r" ) } ) {
            char line[kLineCapacity]{};
            core::u64 kilobytes{};

            while ( std::fgets( line, kLineCapacity, file ) ) {
                if ( std::sscanf( line, "VmHWM: %" SCNu64, &kilobytes ) == 1 ) {
                    result.mPeakResidentBytes = kilobytes * kBytesPerKilobyte;
                }
                else if ( std::sscanf( line, "VmRSS: %" SCNu64, &kilobytes ) == 1 ) {
                    result.mResidentBytes = kilobytes * kBytesPerKilobyte;
                    result.mAvailable = true;
                }
                else if ( std::sscanf( line, "RssAnon: %" SCNu64, &kilobytes ) == 1 ) {
                    result.mPrivateResidentBytes = kilobytes * kBytesPerKilobyte;
                    result.mPrivateBytes += result.mPrivateResidentBytes;
                }
                else if ( std::sscanf( line, "VmSwap: %" SCNu64, &kilobytes ) == 1 ) {
                    result.mPrivateBytes += kilobytes * kBytesPerKilobyte;
                }
            }

            std::fclose( file );
        }
#endif
        return result;
    }

    auto MemoryProfiler::GetSnapshot( MemorySnapshot &snapshot ) noexcept -> void {
        snapshot = {};
        snapshot.mProcess = GetProcessStatistics();
        GetHeapStatistics( snapshot.mHeap );
        snapshot.mTimestampNs = GetTimestampNs();
    }

    auto MemoryProfiler::GetCountersDifference( const AllocationCounters &before, const AllocationCounters &after ) -> MemoryCountersDifference {
        return {
            .mLiveBytes = GetSignedDifference( before.mLiveBytes, after.mLiveBytes ),
            .mBackingBytes = GetSignedDifference( before.mLiveBackingBytes, after.mLiveBackingBytes ),
            .mLiveAllocations = GetSignedDifference( before.mLiveAllocations, after.mLiveAllocations ),
            .mAllocatedBytes = GetSignedDifference( before.mAllocatedBytes, after.mAllocatedBytes ),
            .mFreedBytes = GetSignedDifference( before.mFreedBytes, after.mFreedBytes ),
            .mAllocations = GetSignedDifference( before.mAllocations, after.mAllocations ),
            .mFrees = GetSignedDifference( before.mFrees, after.mFrees ),
        };
    }

    auto MemoryProfiler::GetDifference( const MemorySnapshot &before, const MemorySnapshot &after ) -> MemorySnapshotDifference {
        MemorySnapshotDifference difference{
            .mPrivateBytes = GetSignedDifference( before.mProcess.mPrivateBytes, after.mProcess.mPrivateBytes ),
            .mResidentBytes = GetSignedDifference( before.mProcess.mResidentBytes, after.mProcess.mResidentBytes ),
            .mProcessAvailable = before.mProcess.mAvailable && after.mProcess.mAvailable,
        };
        for ( core::usize kind{}; kind < kAllocationKindCount; ++kind ) {
            difference.mKinds[kind] = GetCountersDifference( before.mHeap.mKinds[kind], after.mHeap.mKinds[kind] );
        }
        return difference;
    }

    static auto AddSample( MemoryProfilerState &state, const MemorySnapshot &snapshot ) -> void {
        MemorySample sample{
            .mTimestampNs = snapshot.mTimestampNs,
            .mPrivateBytes = snapshot.mProcess.mPrivateBytes,
            .mResidentBytes = snapshot.mProcess.mResidentBytes,
            .mProcessAvailable = snapshot.mProcess.mAvailable,
        };
        for ( const auto &kind: snapshot.mHeap.mKinds ) {
            sample.mTrackedBytes += kind.mLiveBytes;
            sample.mTrackedBackingBytes += kind.mLiveBackingBytes;
            sample.mLiveAllocations += kind.mLiveAllocations;
        }
        state.mSamples[state.mSamplesWritten++ % kMemorySampleCapacity] = sample;
        state.mStatistics.mSampleCount = core::as<core::u32>( std::min<core::u64>( state.mSamplesWritten, kMemorySampleCapacity ) );
    }

    // Capture storage bypasses the instrumented allocator, as LLM and Tracy do
    // for their own bookkeeping. No allocation map grows while hooks run.
    // https://dev.epicgames.com/documentation/en-us/unreal-engine/using-the-low-level-memory-tracker-in-unreal-engine#technicalimplementationdetails
    MKT_NODISCARD static auto StartCapture( MemoryProfilerState &state, eastl::string_view name, const MemoryCaptureOptions &options ) -> bool {
        if ( state.mStatistics.mCapturing ) {
            return false;
        }
        state.ReleaseStorage();
        const auto generation{ state.mStatistics.mGeneration + 1 };
        state.mStatistics = {};
        state.mStatistics.mGeneration = generation;
        state.mSamplesWritten = 0;
        state.mOpenScopes = 0;
        state.mAutomaticUsers = 0;
        state.mFreeSlot = kInvalidLiveSlot;
        state.mOptions = options;
        state.mOptions.mEventCapacity = std::clamp( options.mEventCapacity, 1u, kMaximumCaptureEntries );
        state.mOptions.mLiveCapacity = std::clamp( options.mLiveCapacity, 1u, kMaximumCaptureEntries );
        state.mScopes = static_cast<MemoryScopeRecord *>( std::calloc( kMemoryScopeCapacity, sizeof( MemoryScopeRecord ) ) );
        state.mSamples = static_cast<MemorySample *>( std::calloc( kMemorySampleCapacity, sizeof( MemorySample ) ) );
        if ( options.mCaptureAllocations ) {
            state.mStatistics.mEventCapacity = state.mOptions.mEventCapacity;
            state.mStatistics.mLiveCapacity = state.mOptions.mLiveCapacity;
            state.mEvents = static_cast<MemoryAllocationEvent *>( std::calloc( state.mOptions.mEventCapacity, sizeof( MemoryAllocationEvent ) ) );
            state.mLive = static_cast<LiveSlot *>( std::calloc( state.mOptions.mLiveCapacity, sizeof( LiveSlot ) ) );
            state.mBuckets = static_cast<core::u32 *>( std::malloc( state.mOptions.mLiveCapacity * sizeof( core::u32 ) ) );
        }
        if ( !state.mScopes || !state.mSamples || ( options.mCaptureAllocations && ( !state.mEvents || !state.mLive || !state.mBuckets ) ) ) {
            state.ReleaseStorage();
            state.mStatistics = {};
            state.mStatistics.mGeneration = generation;
            return false;
        }
        if ( options.mCaptureAllocations ) {
            std::fill_n( state.mBuckets, state.mOptions.mLiveCapacity, kInvalidLiveSlot );
            for ( core::u32 index{}; index < state.mOptions.mLiveCapacity; ++index ) {
                state.mLive[index].mNext = index + 1 < state.mOptions.mLiveCapacity ? index + 1 : kInvalidLiveSlot;
            }
        }
        state.mFreeSlot = options.mCaptureAllocations ? 0 : kInvalidLiveSlot;
        state.mNextAllocation = 0;
        state.mSamplesWritten = 0;
        state.mOpenScopes = 0;
        state.mAutomaticUsers = 0;
        CopyName( state.mStatistics.mName, name );
        state.mStatistics.mStorageBytes = sizeof( state ) + kMemoryScopeCapacity * sizeof( MemoryScopeRecord ) + kMemorySampleCapacity * sizeof( MemorySample ) +
            state.mStatistics.mEventCapacity * sizeof( MemoryAllocationEvent ) +
            state.mStatistics.mLiveCapacity * ( sizeof( LiveSlot ) + sizeof( core::u32 ) );
        MemoryProfiler::GetSnapshot( state.mStart );
        state.mStatistics.mStartedNs = state.mStart.mTimestampNs;
        state.mStatistics.mCapturing = true;
        AddSample( state, state.mStart );
        sRecording.store( true, std::memory_order_release );
        return true;
    }

    auto MemoryProfiler::StartCapture( eastl::string_view name, const MemoryCaptureOptions &options ) -> bool {
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        return memory::StartCapture( state, name, options );
    }

    static auto StopCapture( MemoryProfilerState &state ) -> void {
        if ( !state.mStatistics.mCapturing ) {
            return;
        }
        // Stop notifications before sampling; a live snapshot is observational
        // while workers run. Stop after joining workers for an exact boundary.
        sRecording.store( false, std::memory_order_release );
        state.mStatistics.mCapturing = false;
        state.mStatistics.mIncompleteScopes = state.mOpenScopes;
        state.mAutomaticUsers = 0;
        MemoryProfiler::GetSnapshot( state.mEnd );
        state.mStatistics.mStoppedNs = state.mEnd.mTimestampNs;
        AddSample( state, state.mEnd );
    }

    auto MemoryProfiler::StopCapture() -> void {
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        memory::StopCapture( state );
    }

    auto MemoryProfiler::ClearCapture() -> bool {
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        if ( state.mStatistics.mCapturing ) {
            return false;
        }
        const auto generation{ state.mStatistics.mGeneration + 1 };
        state.ReleaseStorage();
        state.mStatistics = {};
        state.mStatistics.mGeneration = generation;
        state.mStart = {};
        state.mEnd = {};
        state.mSamplesWritten = 0;
        state.mOpenScopes = 0;
        state.mAutomaticUsers = 0;
        state.mFreeSlot = kInvalidLiveSlot;
        return true;
    }

    auto MemoryProfiler::IsCapturing() noexcept -> bool {
        return sRecording.load( std::memory_order_acquire );
    }

    auto MemoryProfiler::SetAutomaticCaptureEnabled( bool enabled ) noexcept -> void {
        sAutomaticCaptureEnabled.store( enabled, std::memory_order_relaxed );
    }

    auto MemoryProfiler::IsAutomaticCaptureEnabled() noexcept -> bool {
        return sAutomaticCaptureEnabled.load( std::memory_order_relaxed );
    }

    auto MemoryProfiler::Sample() -> void {
        if ( !IsCapturing() ) {
            return;
        }
        MemorySnapshot snapshot{};
        GetSnapshot( snapshot );
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        if ( state.mStatistics.mCapturing ) {
            AddSample( state, snapshot );
        }
    }

    auto MemoryProfiler::GetCaptureStatistics() -> MemoryCaptureStatistics {
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        auto result{ state.mStatistics };
        if ( result.mStorageBytes == 0 ) {
            result.mStorageBytes = sizeof( state );
        }
        if ( result.mCapturing ) {
            result.mIncompleteScopes = state.mOpenScopes;
        }
        return result;
    }

    MKT_NODISCARD static auto GetBucket( const MemoryProfilerState &state, core::u64 address ) -> core::u32 {
        return core::as<core::u32>( ( ( address >> 4 ) * 11400714819323198485ull ) % state.mStatistics.mLiveCapacity );
    }

    static auto AddEvent( MemoryProfilerState &state, const MemoryAllocation &allocation, MemoryAllocationOperation operation, core::u64 now ) -> void {
        const auto index{ state.mStatistics.mAllocationEvents++ };
        if ( index >= state.mStatistics.mEventCapacity ) {
            ++state.mStatistics.mOverwrittenEvents;
        }
        state.mEvents[index % state.mStatistics.mEventCapacity] = {
            .mAllocation = allocation,
            .mTimestampNs = now,
            .mThread = GetThread(),
            .mOperation = operation,
        };
    }

    auto MemoryProfiler::RecordAllocation( void *address, core::usize requested, core::usize backing, core::u32 category, AllocationKind kind ) noexcept -> void {
        if ( !sRecording.load( std::memory_order_acquire ) ) {
            return;
        }
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        if ( !state.mStatistics.mCapturing || !state.mOptions.mCaptureAllocations ) {
            return;
        }
        const MemoryAllocation allocation{
            .mId = ++state.mNextAllocation,
            .mAddress = reinterpret_cast<core::u64>( address ),
            .mRequestedBytes = requested,
            .mBackingBytes = backing,
            .mTimestampNs = GetTimestampNs(),
            .mThread = GetThread(),
            .mCategory = category,
            .mKind = kind,
        };
        if ( state.mFreeSlot != kInvalidLiveSlot ) {
            const auto index{ state.mFreeSlot };
            const auto bucket{ GetBucket( state, allocation.mAddress ) };
            auto &slot{ state.mLive[index] };
            state.mFreeSlot = slot.mNext;
            slot.mAllocation = allocation;
            slot.mNext = state.mBuckets[bucket];
            slot.mUsed = true;
            state.mBuckets[bucket] = index;
            ++state.mStatistics.mLiveAllocations;
            state.mStatistics.mLiveBytes += requested;
        }
        else {
            ++state.mStatistics.mLiveTrackingOverflow;
        }
        AddEvent( state, allocation, MemoryAllocationOperation::eAllocate, allocation.mTimestampNs );
    }

    auto MemoryProfiler::RecordFree( void *address, core::usize requested, core::usize backing, core::u32 category, AllocationKind kind ) noexcept -> void {
        if ( !sRecording.load( std::memory_order_acquire ) ) {
            return;
        }
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        if ( !state.mStatistics.mCapturing || !state.mOptions.mCaptureAllocations ) {
            return;
        }
        MemoryAllocation allocation{
            .mAddress = reinterpret_cast<core::u64>( address ),
            .mRequestedBytes = requested,
            .mBackingBytes = backing,
            .mThread = GetThread(),
            .mCategory = category,
            .mKind = kind,
        };
        auto *link{ &state.mBuckets[GetBucket( state, allocation.mAddress )] };
        while ( *link != kInvalidLiveSlot && state.mLive[*link].mAllocation.mAddress != allocation.mAddress ) {
            link = &state.mLive[*link].mNext;
        }
        if ( *link != kInvalidLiveSlot ) {
            const auto index{ *link };
            auto &slot{ state.mLive[index] };
            allocation = slot.mAllocation;
            *link = slot.mNext;
            slot.mUsed = false;
            slot.mNext = state.mFreeSlot;
            state.mFreeSlot = index;
            --state.mStatistics.mLiveAllocations;
            state.mStatistics.mLiveBytes -= allocation.mRequestedBytes;
        }
        else {
            // ID zero is a pre-existing/unrecorded free, not a matched lifetime.
            // It can also follow live-table overflow, which is reported separately.
            ++state.mStatistics.mUnmatchedFrees;
        }
        AddEvent( state, allocation, MemoryAllocationOperation::eFree, GetTimestampNs() );
    }

    auto MemoryProfiler::GetLiveAllocations( std::span<MemoryAllocation> output, const MemoryAllocationQuery &query ) -> MemoryQueryResult {
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        MemoryQueryResult result{};
        for ( core::u32 index{}; index < state.mStatistics.mLiveCapacity; ++index ) {
            const auto &slot{ state.mLive[index] };
            if ( !slot.mUsed || ( query.mFilterKind && slot.mAllocation.mKind != query.mKind ) ||
                ( query.mCategory != kAllMemoryCategories && slot.mAllocation.mCategory != query.mCategory ) ) {
                continue;
            }
            if ( result.mTotal++ >= query.mOffset && result.mWritten < output.size() ) {
                output[result.mWritten++] = slot.mAllocation;
            }
        }
        return result;
    }

    template<typename T>
    MKT_NODISCARD static auto GetNewestRecords( const T *source, core::usize capacity, core::u64 written, std::span<T> output ) -> core::usize {
        const auto size{ std::min<core::u64>( std::min<core::usize>( capacity, output.size() ), written ) };
        for ( core::usize index{}; index < size; ++index ) {
            output[index] = source[( written - size + index ) % capacity];
        }
        return size;
    }

    auto MemoryProfiler::GetAllocationEvents( std::span<MemoryAllocationEvent> output ) -> core::usize {
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        return GetNewestRecords( state.mEvents, state.mStatistics.mEventCapacity, state.mStatistics.mAllocationEvents, output );
    }

    auto MemoryProfiler::GetScopes( std::span<MemoryScopeRecord> output ) -> core::usize {
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        return GetNewestRecords( state.mScopes, kMemoryScopeCapacity, state.mStatistics.mScopeRecords, output );
    }

    auto MemoryProfiler::GetSamples( std::span<MemorySample> output ) -> core::usize {
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        return GetNewestRecords( state.mSamples, kMemorySampleCapacity, state.mSamplesWritten, output );
    }

    MemoryCapture::MemoryCapture( eastl::string_view name, bool enabled, bool logOnStop, bool sampleProcessScopes )
        : mLogOnStop{ logOnStop } {
        if ( !enabled ) {
            return;
        }
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        if ( !state.mStatistics.mCapturing ) {
            const MemoryCaptureOptions options{ .mSampleProcessScopes = sampleProcessScopes };
            if ( !StartCapture( state, name, options ) ) {
                return;
            }
            state.mAutomaticUsers = 1;
        }
        else if ( state.mAutomaticUsers != 0 ) {
            ++state.mAutomaticUsers;
        }
        else {
            return;
        }
        mGeneration = state.mStatistics.mGeneration;
        mLease = true;
    }

    MemoryCapture::~MemoryCapture() {
        if ( !mLease || !MemoryProfiler::IsCapturing() ) {
            return;
        }
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        if ( state.mStatistics.mGeneration != mGeneration || state.mAutomaticUsers == 0 ) {
            return;
        }
        if ( --state.mAutomaticUsers == 0 ) {
            StopCapture( state );
            if ( mLogOnStop ) {
                // Keep stop/report atomic with respect to the next zone: its
                // capture would otherwise replace these records before logging.
                DumpCaptureLog( state );
            }
        }
    }

    MemoryScope::MemoryScope( core::cstr phase, eastl::string_view name, bool concurrent, std::source_location source ) {
        if ( !MemoryProfiler::IsCapturing() ) {
            return;
        }
        {
            auto &state{ GetProfilerState() };
            const std::lock_guard lock{ state.mMutex };
            if ( !state.mStatistics.mCapturing ) {
                return;
            }
            mGeneration = state.mStatistics.mGeneration;
            mRecord.mProcessSampled = state.mOptions.mSampleProcessScopes;
            ++state.mOpenScopes;
        }
        if ( name.empty() ) {
            name = source.function_name();
            if ( const auto start{ name.find( "mikoto::" ) }; start != eastl::string_view::npos ) {
                name.remove_prefix( start + std::strlen( "mikoto::" ) );
            }
            name = name.substr( 0, name.find( '(' ) );
        }
        CopyName( mRecord.mName, name );
        CopyName( mRecord.mPhase, phase );

        // LLM-style ownership is attached to allocation lifetime, not a sampled
        // process delta. Group automatic tags by source module to keep the tag
        // table bounded; explicit AllocationScope tags can refine nested work.
        // https://dev.epicgames.com/documentation/en-us/unreal-engine/using-the-low-level-memory-tracker-in-unreal-engine#llmtags
        eastl::string_view file{ source.file_name() };
        const auto slash{ file.find_last_of( "/\\" ) };
        auto module{ slash == eastl::string_view::npos ? file : file.substr( slash + 1 ) };
        module = module.substr( 0, module.find_last_of( '.' ) );
        std::array<char, kAllocationCategoryNameCapacity> tag{};
        CopyName( tag, module );
        mTagScope.emplace( tag.data() );
        mRecord.mCategory = GetCurrentAllocationCategory();
        mRecord.mThread = GetThread();
        mRecord.mConcurrent = concurrent;
        mUncaughtExceptions = std::uncaught_exceptions();
        mThreadBefore = GetThreadAllocationStatistics();
        if ( mRecord.mProcessSampled ) {
            mProcessBefore = GetProcessStatistics();
        }
        mRecord.mStartedNs = GetTimestampNs();
        mEnabled = true;
    }

    MemoryScope::~MemoryScope() {
        if ( !mEnabled ) {
            return;
        }
        mRecord.mDurationNs = GetTimestampNs() - mRecord.mStartedNs;
        const auto thread{ GetThreadAllocationStatistics() };
        mRecord.mThreadAllocatedBytes = thread.mAllocatedBytes - mThreadBefore.mAllocatedBytes;
        mRecord.mThreadFreedBytes = thread.mFreedBytes - mThreadBefore.mFreedBytes;
        mRecord.mFailed = std::uncaught_exceptions() > mUncaughtExceptions;
        if ( mRecord.mProcessSampled ) {
            const auto after{ GetProcessStatistics() };
            mRecord.mProcessSampled = mProcessBefore.mAvailable && after.mAvailable;
            mRecord.mPrivateBytes = GetSignedDifference( mProcessBefore.mPrivateBytes, after.mPrivateBytes );
            mRecord.mResidentBytes = GetSignedDifference( mProcessBefore.mResidentBytes, after.mResidentBytes );
        }
        mTagScope.reset();
        if ( !MemoryProfiler::IsCapturing() ) {
            return;
        }
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        if ( state.mStatistics.mGeneration != mGeneration || !state.mStatistics.mCapturing ) {
            return;
        }
        --state.mOpenScopes;
        const auto index{ state.mStatistics.mScopeRecords++ };
        if ( index >= kMemoryScopeCapacity ) {
            ++state.mStatistics.mOverwrittenScopes;
        }
        state.mScopes[index % kMemoryScopeCapacity] = mRecord;
    }

    MemoryCaptureZone::MemoryCaptureZone( core::cstr phase, eastl::string_view name, bool concurrent, std::source_location source )
        : mCapture{ name.empty() ? eastl::string_view{ source.function_name() } : name, MemoryProfiler::IsAutomaticCaptureEnabled(), true, true },
          mScope{ phase, name, concurrent, source } {
    }

    MemoryCaptureZone::~MemoryCaptureZone() = default;

    static auto WriteQuoted( std::FILE *file, eastl::string_view text ) -> void {
        std::fputc( '"', file );
        for ( const auto character: text ) {
            if ( character == '"' ) {
                std::fputc( '"', file );
            }
            std::fputc( character, file );
        }
        std::fputc( '"', file );
    }

    MKT_NODISCARD static auto OpenOutputFile( const std::filesystem::path &path ) -> std::FILE * {
        std::FILE *file{};
#if defined( MIKOTO_PLATFORM_WINDOWS )
        if ( _wfopen_s( &file, path.c_str(), L"wb" ) != 0 ) {
            return nullptr;
        }
#else
        file = std::fopen( path.c_str(), "wb" );
#endif
        return file;
    }

    MKT_NODISCARD static auto CloseOutputFile( std::FILE *file ) -> bool {
        const bool valid{ std::ferror( file ) == 0 };
        return std::fclose( file ) == 0 && valid;
    }

    auto MemoryProfiler::ExportSnapshotCSV( const std::filesystem::path &destination, const MemorySnapshot &snapshot ) -> bool {
        auto *file{ OpenOutputFile( destination ) };
        if ( !file ) {
            return false;
        }
        std::fputs( "tag,kind,requested_bytes,backing_bytes,live_allocations,allocated_bytes,freed_bytes,allocations,frees\n", file );
        for ( core::usize tag{}; tag < snapshot.mHeap.mCategoryCount; ++tag ) {
            for ( core::usize kind{}; kind < kAllocationKindCount; ++kind ) {
                const auto &counter{ snapshot.mHeap.mCategories[tag].mKinds[kind] };
                WriteQuoted( file, snapshot.mHeap.mCategories[tag].mName.data() );
                std::fprintf( file, ",%zu,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n", kind, counter.mLiveBytes, counter.mLiveBackingBytes,
                    counter.mLiveAllocations, counter.mAllocatedBytes, counter.mFreedBytes, counter.mAllocations, counter.mFrees );
            }
        }
        return CloseOutputFile( file );
    }

    static auto WriteJsonString( std::FILE *file, eastl::string_view text ) -> void {
        std::fputc( '"', file );
        for ( const unsigned char character: text ) {
            if ( character == '"' || character == '\\' ) {
                std::fputc( '\\', file );
                std::fputc( character, file );
            }
            else if ( character < 32 ) {
                std::fprintf( file, "\\u%04x", unsigned( character ) );
            }
            else {
                std::fputc( character, file );
            }
        }
        std::fputc( '"', file );
    }

    static auto WriteAllocationJSON( std::FILE *file, const MemoryAllocation &allocation ) -> void {
        std::fprintf( file,
            "{\"id\":%" PRIu64 ",\"address\":\"0x%" PRIx64 "\",\"requested\":%" PRIu64 ",\"backing\":%" PRIu64 ",\"time_ns\":%" PRIu64 ",\"thread\":%" PRIu64 ",\"tag\":%u,\"kind\":%u}",
            allocation.mId, allocation.mAddress, allocation.mRequestedBytes, allocation.mBackingBytes,
            allocation.mTimestampNs, allocation.mThread, allocation.mCategory, static_cast<core::u32>( allocation.mKind ) );
    }

    auto MemoryProfiler::ExportCaptureJSON( const std::filesystem::path &destination ) -> bool {
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        if ( state.mStatistics.mCapturing || state.mStatistics.mStartedNs == 0 ) {
            return false;
        }
        auto *file{ OpenOutputFile( destination ) };
        if ( !file ) {
            return false;
        }
        const auto &statistics{ state.mStatistics };
        std::fputs( "{\"version\":1,\"name\":", file );
        WriteJsonString( file, statistics.mName.data() );
        std::fprintf( file,
            ",\"started_ns\":%" PRIu64 ",\"stopped_ns\":%" PRIu64 ",\"storage_bytes\":%" PRIu64 ",\"overwritten_events\":%" PRIu64 ",\"overwritten_scopes\":%" PRIu64 ",\"live_overflow\":%" PRIu64 ",\"unmatched_frees\":%" PRIu64 ",\"incomplete_scopes\":%" PRIu64 "",
            statistics.mStartedNs, statistics.mStoppedNs, statistics.mStorageBytes, statistics.mOverwrittenEvents,
            statistics.mOverwrittenScopes, statistics.mLiveTrackingOverflow, statistics.mUnmatchedFrees, statistics.mIncompleteScopes );
        std::fprintf( file, ",\"process\":{\"available\":%s,\"private_before\":%" PRIu64 ",\"private_after\":%" PRIu64 ",\"resident_before\":%" PRIu64 ",\"resident_after\":%" PRIu64 "}",
            state.mStart.mProcess.mAvailable && state.mEnd.mProcess.mAvailable ? "true" : "false",
            state.mStart.mProcess.mPrivateBytes, state.mEnd.mProcess.mPrivateBytes, state.mStart.mProcess.mResidentBytes, state.mEnd.mProcess.mResidentBytes );
        std::fputs( ",\"kinds\":[\"EASTL\",\"C++ arrays\"],\"tags\":[", file );
        for ( core::usize tag{}; tag < state.mEnd.mHeap.mCategoryCount; ++tag ) {
            if ( tag != 0 ) {
                std::fputc( ',', file );
            }
            std::fprintf( file, "{\"id\":%zu,\"name\":", tag );
            WriteJsonString( file, state.mEnd.mHeap.mCategories[tag].mName.data() );
            std::fputs( ",\"kinds\":[", file );
            for ( core::usize kind{}; kind < kAllocationKindCount; ++kind ) {
                if ( kind != 0 ) {
                    std::fputc( ',', file );
                }
                const auto &before{ state.mStart.mHeap.mCategories[tag].mKinds[kind] };
                const auto &after{ state.mEnd.mHeap.mCategories[tag].mKinds[kind] };
                std::fprintf( file, "{\"live_before\":%" PRIu64 ",\"live_after\":%" PRIu64 ",\"allocated\":%" PRIu64 ",\"freed\":%" PRIu64 "}",
                    before.mLiveBytes, after.mLiveBytes, after.mAllocatedBytes - before.mAllocatedBytes, after.mFreedBytes - before.mFreedBytes );
            }
            std::fputs( "]}", file );
        }
        std::fputs( "],\"live\":[", file );
        bool separator{};
        for ( core::u32 index{}; index < statistics.mLiveCapacity; ++index ) {
            if ( !state.mLive[index].mUsed ) {
                continue;
            }
            if ( separator ) {
                std::fputc( ',', file );
            }
            separator = true;
            WriteAllocationJSON( file, state.mLive[index].mAllocation );
        }
        std::fputs( "],\"events\":[", file );
        const auto events{ std::min<core::u64>( statistics.mAllocationEvents, statistics.mEventCapacity ) };
        for ( core::u64 index{ statistics.mAllocationEvents - events }; index < statistics.mAllocationEvents; ++index ) {
            if ( index != statistics.mAllocationEvents - events ) {
                std::fputc( ',', file );
            }
            const auto &event{ state.mEvents[index % statistics.mEventCapacity] };
            std::fprintf( file, "{\"operation\":\"%s\",\"time_ns\":%" PRIu64 ",\"thread\":%" PRIu64 ",\"allocation\":",
                event.mOperation == MemoryAllocationOperation::eAllocate ? "allocate" : "free", event.mTimestampNs, event.mThread );
            WriteAllocationJSON( file, event.mAllocation );
            std::fputc( '}', file );
        }
        std::fputs( "],\"scopes\":[", file );
        const auto scopes{ std::min<core::u64>( statistics.mScopeRecords, kMemoryScopeCapacity ) };
        for ( core::u64 index{ statistics.mScopeRecords - scopes }; index < statistics.mScopeRecords; ++index ) {
            if ( index != statistics.mScopeRecords - scopes ) {
                std::fputc( ',', file );
            }
            const auto &scope{ state.mScopes[index % kMemoryScopeCapacity] };
            std::fputs( "{\"phase\":", file );
            WriteJsonString( file, scope.mPhase.data() );
            std::fputs( ",\"name\":", file );
            WriteJsonString( file, scope.mName.data() );
            std::fprintf( file, ",\"time_ns\":%" PRIu64 ",\"duration_ns\":%" PRIu64 ",\"thread\":%" PRIu64 ",\"tag\":%u,\"allocated\":%" PRIu64 ",\"freed\":%" PRIu64 ",\"process_sampled\":%s,\"private_delta\":%" PRId64 ",\"resident_delta\":%" PRId64 ",\"concurrent\":%s,\"exception\":%s}",
                scope.mStartedNs, scope.mDurationNs, scope.mThread, scope.mCategory, scope.mThreadAllocatedBytes, scope.mThreadFreedBytes,
                scope.mProcessSampled ? "true" : "false", scope.mPrivateBytes, scope.mResidentBytes,
                scope.mConcurrent ? "true" : "false", scope.mFailed ? "true" : "false" );
        }
        std::fputs( "],\"samples\":[", file );
        const auto samples{ std::min<core::u64>( state.mSamplesWritten, kMemorySampleCapacity ) };
        for ( core::u64 index{ state.mSamplesWritten - samples }; index < state.mSamplesWritten; ++index ) {
            if ( index != state.mSamplesWritten - samples ) {
                std::fputc( ',', file );
            }
            const auto &sample{ state.mSamples[index % kMemorySampleCapacity] };
            std::fprintf( file, "{\"time_ns\":%" PRIu64 ",\"private\":%" PRIu64 ",\"resident\":%" PRIu64 ",\"tracked\":%" PRIu64 ",\"backing\":%" PRIu64 ",\"live_allocations\":%" PRIu64 ",\"process_available\":%s}",
                sample.mTimestampNs, sample.mPrivateBytes, sample.mResidentBytes, sample.mTrackedBytes, sample.mTrackedBackingBytes,
                sample.mLiveAllocations, sample.mProcessAvailable ? "true" : "false" );
        }
        std::fputs( "]}\n", file );
        return CloseOutputFile( file );
    }


    // Callers hold the profiler-state mutex for a consistent completed report.
    static auto DumpCaptureLog( const MemoryProfilerState &state ) -> void {
        if ( state.mStatistics.mCapturing ) {
            return;
        }
        try {
            if ( !logging::ILogger::GetPtr() ) {
                return;
            }
            const auto difference{ MemoryProfiler::GetDifference( state.mStart, state.mEnd ) };
            MKT_CORE_LOGGER_INFO( "[Memory profiler] {} | private {:+.3f} MiB | resident {:+.3f} MiB | capture storage {:.3f} MiB",
                state.mStatistics.mName.data(), difference.mPrivateBytes / kBytesPerMiB, difference.mResidentBytes / kBytesPerMiB,
                state.mStatistics.mStorageBytes / kBytesPerMiB );
            MKT_CORE_LOGGER_INFO( "[Memory profiler] Process changes are inclusive/can overlap. Thread allocated/freed are actual EASTL/new[] traffic; tag live bytes retain allocation ownership. Third-party malloc/scalar new/GPU memory is outside these hooks." );
            const auto count{ std::min<core::u64>( state.mStatistics.mScopeRecords, kMemoryScopeCapacity ) };
            for ( core::u64 index{ state.mStatistics.mScopeRecords - count }; index < state.mStatistics.mScopeRecords; ++index ) {
                const auto &scope{ state.mScopes[index % kMemoryScopeCapacity] };
                MKT_CORE_LOGGER_INFO( "[Memory profiler][{}] {} | thread allocated {:.3f} MiB / freed {:.3f} MiB | private {:+.3f} MiB | {:.3f} ms{}{}{}",
                    scope.mPhase.data(), scope.mName.data(), scope.mThreadAllocatedBytes / kBytesPerMiB, scope.mThreadFreedBytes / kBytesPerMiB,
                    scope.mPrivateBytes / kBytesPerMiB, scope.mDurationNs / kNanosecondsPerMillisecond,
                    scope.mConcurrent ? " [concurrent]" : "", scope.mFailed ? " [exception]" : "",
                    scope.mProcessSampled ? "" : " [process not sampled]" );
            }
            MKT_CORE_LOGGER_INFO( "[Memory profiler] {} captured live blocks ({} bytes); overwritten events/scopes {}/{}; live-table overflow {}; unmatched frees {}; incomplete scopes {}.",
                state.mStatistics.mLiveAllocations, state.mStatistics.mLiveBytes, state.mStatistics.mOverwrittenEvents, state.mStatistics.mOverwrittenScopes,
                state.mStatistics.mLiveTrackingOverflow, state.mStatistics.mUnmatchedFrees, state.mStatistics.mIncompleteScopes );
        }
        catch ( ... ) {
            // Diagnostics must not replace an initialization failure while
            // unwinding, or throw from a scoped capture's destructor.
        }
    }

    auto MemoryProfiler::DumpCaptureLog() -> void {
        auto &state{ GetProfilerState() };
        const std::lock_guard lock{ state.mMutex };
        memory::DumpCaptureLog( state );
    }

}// namespace mikoto::memory
