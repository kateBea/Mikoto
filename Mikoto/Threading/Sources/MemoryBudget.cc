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

#include <Threading/MemoryBudget.hh>

namespace mikoto::threading {

    MemoryBudget::MemoryBudget( const core::u64 bytes )
        : mBytes{ bytes } {
    }

    auto MemoryBudget::GetUsedBytes() const -> core::u64 {
        const std::lock_guard lock{ mMutex };
        return mUsed;
    }

    MemoryBudget::Share::Share( MemoryBudget &budget, const core::u64 bytes )
        : mBudget{ budget },
          mBytes{ eastl::min( bytes, budget.mBytes ) } {
        std::unique_lock lock{ mBudget.mMutex };
        mBudget.mGivenBack.wait( lock, [this]() { return mBudget.mUsed + mBytes <= mBudget.mBytes; } );
        mBudget.mUsed += mBytes;
    }

    MemoryBudget::Share::~Share() {
        {
            const std::lock_guard lock{ mBudget.mMutex };
            mBudget.mUsed -= mBytes;
        }

        mBudget.mGivenBack.notify_all();
    }
}// namespace mikoto::threading
