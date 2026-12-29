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
#include <mutex>
#include <thread>

#include <EASTL/algorithm.h>
#include <EASTL/vector.h>

#include <Core/String.hh>
#include <Core/WorkStatus.hh>

namespace mikoto::core {

    struct Work {
        u64 mID{};
        eastl::string mText{};
    };

    static std::mutex gMutex{};
    static eastl::vector<Work> gWork{};// The newest last.
    static u64 gLastID{};

    static WorkStatus::Listener gListener{};// Only touched by the thread that listens.
    static std::atomic<std::thread::id> gListeningThread{};

    auto WorkStatus::SetListener( Listener listener ) -> void {
        gListener = eastl::move( listener );
        gListeningThread = gListener ? std::this_thread::get_id() : std::thread::id{};
    }

    auto WorkStatus::IsListening() -> bool {
        return gListeningThread.load( std::memory_order_relaxed ) == std::this_thread::get_id();
    }

    auto WorkStatus::Update() -> void {
        if ( IsListening() ) {
            gListener();
        }
    }

    auto WorkStatus::GetText() -> eastl::string {
        const std::lock_guard lock{ gMutex };
        return gWork.empty() ? eastl::string{} : gWork.back().mText;
    }

    WorkScope::WorkScope( const eastl::string_view verb, const eastl::string_view subject ) {
        if ( gListeningThread.load( std::memory_order_relaxed ) == std::thread::id{} ) {
            return;
        }

        {
            const std::lock_guard lock{ gMutex };
            mID = ++gLastID;
            gWork.push_back( { .mID = mID, .mText = string::Format( "{} {}", verb, subject ) } );
        }

        // Nobody looks up by itself while this thread works.
        WorkStatus::Update();
    }

    WorkScope::~WorkScope() {
        if ( mID != 0 ) {
            const std::lock_guard lock{ gMutex };
            eastl::erase_if( gWork, [this]( const Work &work ) { return work.mID == mID; } );
        }
    }
}// namespace mikoto::core
