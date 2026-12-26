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

#include <EASTL/numeric_limits.h>
#include <EASTL/utility.h>

#include <Core/Profiler.hh>

#include <Renderer/Rhi/SubmittedWork.hh>

namespace mikoto::renderer::rhi {

    auto SubmittedWork::Add( const core::u64 value, const SubmitInfo &submitInfo, eastl::vector<core::u64> recordings ) -> void {
        Submission submission{
            .mValue = value,
            .mCommands = { submitInfo.mCommands.begin(), submitInfo.mCommands.end() },
            .mRecordings = eastl::move( recordings ),
        };

        submission.mFences.reserve( submitInfo.mWaits.size() + submitInfo.mSignals.size() );

        for ( const auto &wait: submitInfo.mWaits ) {
            submission.mFences.push_back( wait.mSignalFence );
        }

        for ( const auto &signal: submitInfo.mSignals ) {
            submission.mFences.push_back( signal.mSignalFence );
        }

        const std::lock_guard lock{ mMutex };
        mSubmissions.push_back( eastl::move( submission ) );
    }

    auto SubmittedWork::Collect( const core::u64 completed, ResourceLifetimes *lifetimes ) -> void {
        MKT_BEGIN_PROFILER();
        eastl::vector<Submission> finished{};

        {
            const std::lock_guard lock{ mMutex };

            while ( !mSubmissions.empty() && mSubmissions.front().mValue <= completed ) {
                finished.push_back( eastl::move( mSubmissions.front() ) );
                mSubmissions.pop_front();
            }
        }

        if ( lifetimes ) {
            for ( const auto &submission: finished ) {
                for ( const auto recording: submission.mRecordings ) {
                    lifetimes->EndRecording( recording );
                }
            }
        }

        // Without the lock: the last handle to a list destroys it here.
        finished.clear();
    }

    auto SubmittedWork::Clear( ResourceLifetimes *lifetimes ) -> void {
        Collect( eastl::numeric_limits<core::u64>::max(), lifetimes );
    }

    auto SubmittedWork::GetCount() const -> core::usize {
        const std::lock_guard lock{ mMutex };
        return mSubmissions.size();
    }
}// namespace mikoto::renderer::rhi
