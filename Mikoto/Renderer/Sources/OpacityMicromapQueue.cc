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
#include <mutex>

#include <EASTL/utility.h>

#include <Core/Profiler.hh>

#include <Memory/HeapAllocator.hh>

#include <Logging/Logger.hh>

#include <Assets/ImageProcessing.hh>
#include <Assets/TextureCook.hh>

#include <Threading/TaskService.hh>

#include <Renderer/RayTracing/OpacityMicromapQueue.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    // Each holds a decoded image, so not one per worker.
    static constexpr u32 kMaximumJobs{ 4 };

    struct OpacityMicromapQueue::Batch {
        std::mutex mMutex{};
        eastl::vector<eastl::vector<OpacityMicromapRequest>> mGroups{};
        eastl::vector<OpacityMicromapResult> mResults{};
        u32 mRunningJobs{};

        /** The next image's surfaces, or none. */
        MKT_NODISCARD auto Take() -> eastl::vector<OpacityMicromapRequest>;

        auto Bake() -> void;
    };

    auto OpacityMicromapQueue::Batch::Take() -> eastl::vector<OpacityMicromapRequest> {
        const std::lock_guard lock{ mMutex };

        if ( mGroups.empty() ) {
            --mRunningJobs;
            return {};
        }

        auto group{ eastl::move( mGroups.back() ) };
        mGroups.pop_back();
        return group;
    }

    auto OpacityMicromapQueue::Batch::Bake() -> void {
        MKT_BEGIN_PROFILER();

        for ( auto group{ Take() }; !group.empty(); group = Take() ) {
            const auto &path{ group.front().mImagePath };
            asset::ImageHandle image{};
            bool isReadable{ true };

            try {
                if ( !path.IsEmpty() ) {
                    image = asset::DecompressImage( asset::ProcessImage2D( path ) );
                    isReadable = !image.IsEmpty();
                }
            } catch ( const std::exception &error ) {
                isReadable = false;
                MKT_CORE_LOGGER_WARN( "No opacity micromaps for '{}': {}", path.GetC_Str(), error.what() );
            }

            for ( auto &request: group ) {
                OpacityMicromapResult result{ .mKey = request.mKey };

                if ( isReadable ) {
                    request.mInputs.mUvs = request.mUvs;
                    request.mInputs.mColors = request.mColors;
                    request.mInputs.mIndices = request.mIndices;
                    request.mInputs.mImage = image.GetPtr();
                    result.mMicromap = BakeOpacityMicromap( request.mInputs );
                }

                const std::lock_guard lock{ mMutex };
                mResults.push_back( eastl::move( result ) );
            }
        }
    }

    auto OpacityMicromapQueue::Add( OpacityMicromapRequest request ) -> void {
        mAdded[request.mImagePath.GetC_Str()].push_back( eastl::move( request ) );
    }

    auto OpacityMicromapQueue::Submit() -> void {
        const memory::AllocationScope memoryOwner{ "Renderer/Ray tracing" };

        // One batch at a time; what comes meanwhile goes with the next.
        if ( mAdded.empty() || mRunning ) {
            return;
        }

        mRunning = eastl::make_shared<Batch>();

        for ( auto &[path, group]: mAdded ) {
            mRunning->mGroups.push_back( eastl::move( group ) );
        }

        mAdded.clear();
        mRunning->mRunningJobs = eastl::min( kMaximumJobs, static_cast<u32>( mRunning->mGroups.size() ) );

        const u32 jobs{ mRunning->mRunningJobs };

        for ( u32 job{}; job < jobs; ++job ) {
            threading::TaskService::Get()->ExecuteWorkerTask( [batch = mRunning]() -> void {
                batch->Bake();
            } );
        }
    }

    auto OpacityMicromapQueue::TakeResults() -> eastl::vector<OpacityMicromapResult> {
        if ( !mRunning ) {
            return {};
        }

        {
            const std::lock_guard lock{ mRunning->mMutex };

            if ( mRunning->mRunningJobs != 0 ) {
                return {};
            }
        }

        auto results{ eastl::move( mRunning->mResults ) };
        mRunning.reset();
        return results;
    }
}// namespace mikoto::renderer
