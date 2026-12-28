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

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
#include <thread>

#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Memory/HeapAllocator.hh>
#include <Memory/MemoryProfiler.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <Platform/Windows/Windows.hh>
#elif defined( __GLIBC__ )
#include <malloc.h>
#endif

#if defined( MIKOTO_PLATFORM_WINDOWS ) && defined( _DEBUG )
#include <crtdbg.h>
#endif

namespace mikoto::memory {
    static constexpr core::usize kHeapShardCount{ 16 };
    static constexpr core::usize kHeapShardAlignment{ 64 };
    static constexpr core::u64 kNameHashOffset{ 14695981039346656037ull };
    static constexpr core::u64 kNameHashPrime{ 1099511628211ull };
    static constexpr core::usize kCategoryCacheCapacity{ 16 };
    static constexpr core::u32 kNoAllocationCategory{ std::numeric_limits<core::u32>::max() };
    static constexpr core::u32 kOverflowCategory{ 1 };

    struct HeapLock {
        std::atomic_flag mFlag{};

        auto Lock() noexcept -> void;
        auto Unlock() noexcept -> void;
    };

    struct HeapLockGuard : public core::INonCopyable, public core::INonMoveable {
        HeapLock& mLock;

        explicit HeapLockGuard( HeapLock& lock ) noexcept;
        ~HeapLockGuard();

        DISABLE_COPY_AND_MOVE_FOR( HeapLockGuard );
    };

    struct alignas( kHeapShardAlignment ) HeapShard {
        HeapLock mLock{};
        std::array<AllocationCounters, kAllocationKindCount> mKinds{};
        std::array<std::array<AllocationCounters, kAllocationSizeLimits.size()>, kAllocationKindCount> mSizes{};
        std::array<std::array<AllocationCounters, kAllocationKindCount>, kAllocationCategoryCapacity> mCategories{};
    };

    struct HeapCategory {
        core::u64 mHash{};
        std::array<char, kAllocationCategoryNameCapacity> mName{};
    };

    struct HeapState {
        HeapLock mCategoryLock{};
        core::u32 mCategoryCount{ 2 };
        std::array<HeapCategory, kAllocationCategoryCapacity> mCategories{
            HeapCategory{ .mName = { "Untagged" } },
            HeapCategory{ .mName = { "Other categories (capacity reached)" } },
        };
        std::atomic<core::u32> mNextShard{};
        std::array<HeapShard, kHeapShardCount> mShards{};
    };

    struct HeapHeader {
        void* mBase{};
        core::usize mRequestedBytes{};
        core::usize mBackingBytes{};
        core::u32 mCategory{};
        core::u16 mShard{};
        core::u8 mKind{};
        core::u8 mSizeBucket{};
    };

    struct CategoryCacheEntry {
        core::u64 mHash{};
        core::u32 mCategory{};
    };

    // No service startup/shutdown, containers or dynamically initialized state:
    // allocation hooks also run during static initialization and destruction.
    // Each thread normally updates its own shard; cross-thread frees use the
    // shard stored with the block. A snapshot only locks one shard at a time.
    static constinit HeapState sHeap{};
    static thread_local ThreadAllocationStatistics sThreadStatistics{};
    static constexpr std::array<core::cstr, kAllocationKindCount> kAllocationPools{ "Mikoto/EASTL", "Mikoto/C++ arrays" };
    static thread_local core::u32 sCategory{ kNoAllocationCategory };
    static thread_local std::array<CategoryCacheEntry, kCategoryCacheCapacity> sCategoryCache{};

    auto HeapLock::Lock() noexcept -> void {
        while ( mFlag.test_and_set( std::memory_order_acquire ) ) {
            std::this_thread::yield();
        }
    }

    auto HeapLock::Unlock() noexcept -> void {
        mFlag.clear( std::memory_order_release );
    }

    HeapLockGuard::HeapLockGuard( HeapLock& lock ) noexcept
        : mLock{ lock } {
        mLock.Lock();
    }

    HeapLockGuard::~HeapLockGuard() {
        mLock.Unlock();
    }

    MKT_NODISCARD static auto GetCategory( core::cstr name ) noexcept -> core::u32 {
        if ( !name || !name[0] ) {
            return 0;
        }

        core::u64 hash{ kNameHashOffset };
        core::usize length{};
        
        for ( const auto* character{ name }; *character; ++character ) {
            hash = ( hash ^ static_cast<unsigned char>( *character ) ) * kNameHashPrime;
            ++length;
        }

        core::usize copied{ length < kAllocationCategoryNameCapacity ? length : kAllocationCategoryNameCapacity - 1 };
        while ( copied > 0 && copied < length &&
                ( static_cast<unsigned char>( name[copied] ) & 0xc0 ) == 0x80 ) {
            --copied;
        }

        auto& cached{ sCategoryCache[hash % kCategoryCacheCapacity] };
        if ( cached.mHash == hash && ( cached.mCategory == kOverflowCategory ||
               std::strncmp( sHeap.mCategories[cached.mCategory].mName.data(), name, copied ) == 0 ) ) {
            return cached.mCategory;
        }

        const HeapLockGuard lock{ sHeap.mCategoryLock };
        for ( core::u32 index{ 2 }; index < sHeap.mCategoryCount; ++index ) {
            const auto& category{ sHeap.mCategories[index] };

            if ( category.mHash == hash && std::strncmp( category.mName.data(), name, copied ) == 0 ) {
                cached = { 
                    .mHash = hash, 
                    .mCategory = index 
                };

                return index;
            }
        }

        if ( sHeap.mCategoryCount == kAllocationCategoryCapacity ) {
            cached = { .mHash = hash, .mCategory = kOverflowCategory };
            return kOverflowCategory;
        }

        const auto index{ sHeap.mCategoryCount++ };
        auto& category{ sHeap.mCategories[index] };
        
        category.mHash = hash;
        std::memcpy( category.mName.data(), name, copied );

        category.mName[copied] = '\0';
        cached = { .mHash = hash, .mCategory = index };
        
        return index;
    }

    MKT_NODISCARD static auto GetShard() noexcept -> core::u16 {
        static thread_local const core::u16 index{
            static_cast<core::u16>( sHeap.mNextShard.fetch_add( 1, std::memory_order_relaxed ) % kHeapShardCount )
        };

        return index;
    }

    static auto AddCounters( AllocationCounters& target, const AllocationCounters& source ) noexcept -> void {
        target.mLiveBytes += source.mLiveBytes;
        target.mLiveBackingBytes += source.mLiveBackingBytes;
        target.mLiveAllocations += source.mLiveAllocations;
        target.mAllocatedBytes += source.mAllocatedBytes;
        target.mFreedBytes += source.mFreedBytes;
        target.mAllocations += source.mAllocations;
        target.mFrees += source.mFrees;
        target.mFailures += source.mFailures;
    }

    static auto RecordAllocation( AllocationCounters& counters, const HeapHeader& header ) noexcept -> void {
        counters.mLiveBytes += header.mRequestedBytes;
        counters.mLiveBackingBytes += header.mBackingBytes;
        ++counters.mLiveAllocations;
        counters.mAllocatedBytes += header.mRequestedBytes;
        ++counters.mAllocations;
    }

    static auto RecordFree( AllocationCounters& counters, const HeapHeader& header ) noexcept -> void {
        counters.mLiveBytes -= header.mRequestedBytes;
        counters.mLiveBackingBytes -= header.mBackingBytes;
        --counters.mLiveAllocations;
        counters.mFreedBytes += header.mRequestedBytes;
        ++counters.mFrees;
    }

    static auto RecordFailure( const HeapHeader& header ) noexcept -> void {
        auto& shard{ sHeap.mShards[header.mShard] };
        const HeapLockGuard lock{ shard.mLock };
        ++shard.mKinds[header.mKind].mFailures;
        ++shard.mCategories[header.mCategory][header.mKind].mFailures;
        ++shard.mSizes[header.mKind][header.mSizeBucket].mFailures;
    }

    MKT_NODISCARD static auto AllocateHeap( core::usize size, core::usize alignment, core::usize offset,
        AllocationKind kind, core::cstr name, MKT_UNUSED core::cstr file, MKT_UNUSED int line ) -> void* {
        core::u8 bucket{};
        
        while ( size > kAllocationSizeLimits[bucket] ) {
            ++bucket;
        }

        HeapHeader header{
            .mRequestedBytes = size,
            .mCategory = sCategory == kNoAllocationCategory ? GetCategory( name ) : sCategory,
            .mShard = GetShard(),
            .mKind = static_cast<core::u8>( kind ),
            .mSizeBucket = bucket,
        };

        const auto maximum{ std::numeric_limits<core::usize>::max() };
        const core::usize payload{ size ? size : 1 };

        if ( alignment == 0 || ( alignment & ( alignment - 1 ) ) != 0 ||
             alignment - 1 > maximum - sizeof( HeapHeader ) ||
             payload > maximum - sizeof( HeapHeader ) - ( alignment - 1 ) ) {
            RecordFailure( header );
            throw std::bad_alloc{};
        }

        header.mBackingBytes = payload + sizeof( HeapHeader ) + alignment - 1;
        
        for ( ;; ) {
#if defined( MIKOTO_PLATFORM_WINDOWS ) && defined( _DEBUG )
            header.mBase = _malloc_dbg( header.mBackingBytes, _NORMAL_BLOCK, file, line );
#else
            header.mBase = std::malloc( header.mBackingBytes );
#endif
            if ( header.mBase ) {
                break;
            }

            // Invoke user recovery outside all tracker locks. A handler may
            // free tracked blocks or allocate memory of its own before retry.
            try {
                const auto handler{ std::get_new_handler() };
                if ( !handler ) {
                    throw std::bad_alloc{};
                }

                handler();
            }
            catch ( ... ) {
                RecordFailure( header );
                throw;
            }
        }

        // EASTL requires (address + offset) % alignment == 0, including nonzero
        // offsets. Such an address may not align HeapHeader itself; memcpy is
        // intentional here and on free. Metadata travels with the block rather
        // than a pointer map which would allocate recursively or grow forever.
        // Contract: https://github.com/electronicarts/EASTL/blob/master/include/EASTL/allocator.h
        const auto start{ reinterpret_cast<core::ptr>( header.mBase ) + sizeof( HeapHeader ) };
        const auto padding{ ( 0 - ( start + ( offset & ( alignment - 1 ) ) ) ) & ( alignment - 1 ) };
        auto* memory{ reinterpret_cast<unsigned char*>( start + padding ) };
        std::memcpy( memory - sizeof( HeapHeader ), &header, sizeof( header ) );

        auto& shard{ sHeap.mShards[header.mShard] };
        {
            const HeapLockGuard lock{ shard.mLock };
            RecordAllocation( shard.mKinds[header.mKind], header );
            RecordAllocation( shard.mCategories[header.mCategory][header.mKind], header );
            RecordAllocation( shard.mSizes[header.mKind][header.mSizeBucket], header );
        }

        sThreadStatistics.mAllocatedBytes += size;
        ++sThreadStatistics.mAllocations;
        MemoryProfiler::RecordAllocation( memory, size, header.mBackingBytes, header.mCategory, kind );
        // Tracy's named memory pools can correlate these events with CPU zones
        // and callstacks configured in its client. Keep both notifications after
        // shard locks, and free notification before the address can be reused.
        // https://github.com/wolfpld/tracy/blob/master/public/tracy/Tracy.hpp
        MKT_PROFILE_MEMORY_ALLOC( memory, size, kAllocationPools[header.mKind] );
        return memory;
    }

    static auto FreeHeap( void* memory ) noexcept -> void {
        if ( !memory ) {
            return;
        }

        HeapHeader header{};
        std::memcpy( &header, static_cast<unsigned char*>( memory ) - sizeof( header ), sizeof( header ) );
        
        auto& shard{ sHeap.mShards[header.mShard] };
        {
            const HeapLockGuard lock{ shard.mLock };
            RecordFree( shard.mKinds[header.mKind], header );
            RecordFree( shard.mCategories[header.mCategory][header.mKind], header );
            RecordFree( shard.mSizes[header.mKind][header.mSizeBucket], header );
        }

        sThreadStatistics.mFreedBytes += header.mRequestedBytes;
        ++sThreadStatistics.mFrees;
        MemoryProfiler::RecordFree( memory, header.mRequestedBytes, header.mBackingBytes, header.mCategory, static_cast<AllocationKind>( header.mKind ) );
        MKT_PROFILE_MEMORY_FREE( memory, kAllocationPools[header.mKind] );

#if defined( MIKOTO_PLATFORM_WINDOWS ) && defined( _DEBUG )
        _free_dbg( header.mBase, _NORMAL_BLOCK );
#else
        std::free( header.mBase );
#endif
    }

    auto GetHeapStatistics( HeapStatistics& statistics ) noexcept -> void {
        statistics = {};
        statistics.mTrackerBytes = sizeof( sHeap );
        statistics.mEastlNamesEnabled = EASTL_NAME_ENABLED && EASTL_DEBUGPARAMS_LEVEL > 0;
        {
            const HeapLockGuard lock{ sHeap.mCategoryLock };
            statistics.mCategoryCount = sHeap.mCategoryCount;
            for ( core::usize index{}; index < statistics.mCategoryCount; ++index ) {
                statistics.mCategories[index].mName = sHeap.mCategories[index].mName;
            }
        }

        for ( auto& shard: sHeap.mShards ) {
            const HeapLockGuard lock{ shard.mLock };
            for ( core::usize kind{}; kind < kAllocationKindCount; ++kind ) {
                AddCounters( statistics.mKinds[kind], shard.mKinds[kind] );

                for ( core::usize bucket{}; bucket < kAllocationSizeLimits.size(); ++bucket ) {
                    AddCounters( statistics.mSizes[kind][bucket], shard.mSizes[kind][bucket] );
                }

                // A category registered after our name snapshot belongs to the
                // next refresh, but still contributes to this shard's totals.
                for ( core::usize category{}; category < statistics.mCategoryCount; ++category ) {
                    AddCounters( statistics.mCategories[category].mKinds[kind], shard.mCategories[category][kind] );
                }
            }
        }
    }

    auto GetThreadAllocationStatistics() noexcept -> ThreadAllocationStatistics {
        return sThreadStatistics;
    }

    auto GetCurrentAllocationCategory() noexcept -> core::u32 {
        return sCategory == kNoAllocationCategory ? 0u : sCategory;
    }

    AllocationScope::AllocationScope( core::cstr name ) noexcept
        : mPreviousCategory{ sCategory } {
        sCategory = GetCategory( name );
    }

    AllocationScope::AllocationScope( const core::u32 category ) noexcept
        : mPreviousCategory{ sCategory } {
        sCategory = category == 0 ? kNoAllocationCategory : category;
    }

    AllocationScope::~AllocationScope() {
        sCategory = mPreviousCategory;
    }

    auto ReturnFreeMemory() noexcept -> void {
#if defined( MIKOTO_PLATFORM_WINDOWS )
        // Without a heap, all of them.
        // https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapsetinformation
        HEAP_OPTIMIZE_RESOURCES_INFORMATION information{
            .Version = HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION,
        };
        HeapSetInformation( nullptr, HeapOptimizeResources, &information, sizeof( information ) );
#elif defined( __GLIBC__ )
        malloc_trim( 0 );
#endif
    }
}

// Ascendant demonstrates isolating EASTL hooks and exposing allocator metrics:
// https://github.com/vblanco20-1/Project-Ascendant/blob/main/src/core/malloc_replacement.cpp
// Here the CRT remains the backing heap, with Mikoto-owned metadata/accounting.
// Unlike a whole-process replacement, scalar new and third-party malloc stay
// outside these counters. All array overloads must share one free family because
// EASTL releases even aligned/offset allocations through ordinary delete[].
auto operator new[]( std::size_t size, std::size_t alignment, std::size_t offset,
    const char* name, MKT_UNUSED int flags, MKT_UNUSED unsigned debugFlags, const char* file, int line ) -> void* {
    return mikoto::memory::AllocateHeap( size, alignment, offset, mikoto::memory::AllocationKind::eEastl, name, file, line );
}

auto operator new[]( std::size_t size, const char* name, int flags, unsigned debugFlags,
    const char* file, int line ) -> void* {
    return ::operator new[]( size, __STDCPP_DEFAULT_NEW_ALIGNMENT__, 0, name, flags, debugFlags, file, line );
}

auto operator new[]( std::size_t size ) -> void* {
    return mikoto::memory::AllocateHeap( size, __STDCPP_DEFAULT_NEW_ALIGNMENT__, 0,
        mikoto::memory::AllocationKind::eArray, nullptr, nullptr, 0 );
}

auto operator new[]( std::size_t size, std::align_val_t alignment ) -> void* {
    return mikoto::memory::AllocateHeap( size, static_cast<std::size_t>( alignment ), 0,
        mikoto::memory::AllocationKind::eArray, nullptr, nullptr, 0 );
}

auto operator new[]( std::size_t size, const std::nothrow_t& ) noexcept -> void* {
    try {
        return ::operator new[]( size );
    }
    catch ( ... ) {
        return nullptr;
    }
}

auto operator new[]( std::size_t size, std::align_val_t alignment, const std::nothrow_t& ) noexcept -> void* {
    try {
        return ::operator new[]( size, alignment );
    }
    catch ( ... ) {
        return nullptr;
    }
}

auto operator delete[]( void* memory ) noexcept -> void {
    mikoto::memory::FreeHeap( memory );
}

auto operator delete[]( void* memory, std::size_t ) noexcept -> void {
    ::operator delete[]( memory );
}

auto operator delete[]( void* memory, std::align_val_t ) noexcept -> void {
    ::operator delete[]( memory );
}

auto operator delete[]( void* memory, std::size_t, std::align_val_t ) noexcept -> void {
    ::operator delete[]( memory );
}

auto operator delete[]( void* memory, const std::nothrow_t& ) noexcept -> void {
    ::operator delete[]( memory );
}

auto operator delete[]( void* memory, std::align_val_t, const std::nothrow_t& ) noexcept -> void {
    ::operator delete[]( memory );
}

auto operator delete[]( void* memory, const char*, int, unsigned, const char*, int ) noexcept -> void {
    ::operator delete[]( memory );
}

auto operator delete[]( void* memory, std::size_t, std::size_t,
    const char*, int, unsigned, const char*, int ) noexcept -> void {
    ::operator delete[]( memory );
}