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

#include <EASTL/algorithm.h>
#include <EASTL/numeric_limits.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Rhi/DeviceObject.hh>
#include <Renderer/Rhi/ResourceLifetimes.hh>

namespace mikoto::renderer::rhi {
    using namespace mikoto::core;

    auto ResourceLifetimes::BeginRecording( const eastl::string_view name ) -> u64 {
        const std::lock_guard lock{ mMutex };
        mRecordings.push_back( Recording{
            .mNumber = ++mLatest,
            .mName = eastl::string{ name },
        } );
        return mLatest;
    }

    auto ResourceLifetimes::EndRecording( const u64 recording ) -> void {
        if ( recording == 0 ) {
            return;
        }

        const std::lock_guard lock{ mMutex };
        const auto found{ eastl::find_if( mRecordings.begin(), mRecordings.end(), [recording]( const Recording &entry ) {
            return entry.mNumber == recording;
        } ) };

        if ( found != mRecordings.end() ) {
            mRecordings.erase( found );
        }
    }

    auto ResourceLifetimes::Retire( const DeviceObject &object ) -> void {
        const std::lock_guard lock{ mMutex };

        // One that was taken back from here and let go of again waits in its old place, but longer.
        const bool isWaiting{ object.mRetiredAt != DeviceObject::kNotRetired };
        object.mRetiredAt = mLatest;

        if ( !isWaiting ) {
            mObjects.push_back( &object );
        }
    }

    auto ResourceLifetimes::Destroy( const u64 end ) -> bool {
        eastl::vector<const DeviceObject *> ready{};

        {
            const std::lock_guard lock{ mMutex };

            while ( !mObjects.empty() && mObjects.front()->mRetiredAt < end ) {
                const auto *object{ mObjects.front() };
                mObjects.pop_front();
                object->mRetiredAt = DeviceObject::kNotRetired;

                if ( object->GetRefCount() == 0 ) {
                    ready.push_back( object );
                }
            }
        }

        // Without the lock: a texture may hold the last handle to its memory, which retires in turn.
        for ( const auto *object: ready ) {
            delete object;
        }

        return !ready.empty();
    }

    auto ResourceLifetimes::Collect() -> void {
        MKT_BEGIN_PROFILER();
        u64 end{};

        {
            const std::lock_guard lock{ mMutex };
            end = mRecordings.empty() ? mLatest + 1 : mRecordings.front().mNumber;

            for ( auto &recording: mRecordings ) {
                if ( ++recording.mAge == kForgottenAge ) {
                    MKT_CORE_LOGGER_WARN( "The command list \"{}\" was opened {} frames ago and never finished. Nothing on the graphics card is freed until it is.",
                        recording.mName.c_str(), kForgottenAge );
                }
            }
        }

        ( void )Destroy( end );
    }

    auto ResourceLifetimes::Clear() -> void {
        MKT_BEGIN_PROFILER();

        while ( Destroy( eastl::numeric_limits<u64>::max() ) ) {
        }
    }

    auto ResourceLifetimes::GetStatistics() const -> LifetimeStatistics {
        const std::lock_guard lock{ mMutex };
        return LifetimeStatistics{
            .mWaitingObjects = mObjects.size(),
            .mOpenRecordings = mRecordings.size(),
        };
    }
}
