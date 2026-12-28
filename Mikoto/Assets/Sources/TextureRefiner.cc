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

#include <exception>

#include <EASTL/algorithm.h>
#include <EASTL/utility.h>

#include <Logging/Logger.hh>

#include <Assets/TextureCook.hh>
#include <Assets/TextureRefiner.hh>
#include <Assets/Utility.hh>

#include <Memory/HeapAllocator.hh>

namespace mikoto::asset {
    using namespace mikoto::core;

    // One thread for every four that import.
    static constexpr u32 kImportShare{ 4 };

    auto TextureRefiner::Initialize() -> void {
        const u32 count{ eastl::max( 1u, GetImportWorkerCount() / kImportShare ) };

        for ( u32 index{}; index < count; ++index ) {
            mThreads.emplace_back( [this]( const std::stop_token &stop ) { Run( stop ); } );
        }

        mIsInitialized = true;
    }

    auto TextureRefiner::Shutdown() -> void {
        Clear();

        for ( auto &thread: mThreads ) {
            thread.request_stop();
        }

        mThreads.clear();

        mIsInitialized = false;
    }

    auto TextureRefiner::Add( const filesystem::Path &source, const TextureKind kind ) -> void {
        {
            const std::lock_guard lock{ mMutex };
            const auto isSame{ [&]( const Job &job ) { return job.mKind == kind && job.mSource == source; } };

            if ( eastl::any_of( mJobs.begin(), mJobs.end(), isSame ) ) {
                return;
            }

            mJobs.push_back( { source, kind } );
        }

        mWork.notify_one();
    }

    auto TextureRefiner::Clear() -> void {
        const std::lock_guard lock{ mMutex };
        mJobs.clear();
    }

    auto TextureRefiner::Run( const std::stop_token &stop ) -> void {
        const memory::AllocationScope memoryOwner{ "Assets/Textures" };

        const SerialImportScope serial{};

        while ( true ) {
            Job job{};
            {
                std::unique_lock lock{ mMutex };

                if ( !mWork.wait( lock, stop, [this] { return !mJobs.empty(); } ) ) {
                    return;
                }

                job = eastl::move( mJobs.front() );
                mJobs.pop_front();
            }

            try {
                RefineTextureImage( job.mSource, job.mKind );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_WARN( "Texture '{}' keeps its preview: {}", job.mSource.GetC_Str(), error.what() );
            }
        }
    }
}
