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


#ifndef MIKOTO_THREADING_MEMORY_BUDGET_HH
#define MIKOTO_THREADING_MEMORY_BUDGET_HH

#include <condition_variable>
#include <mutex>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::threading {

    /**
     * Keeps work that runs side by side within an amount of memory: whoever wants to start says how much it takes, and
     * waits while that doesn't fit. Work that is larger than all of it runs alone.
     */
    class MemoryBudget final {
    public:
        /** A part of the budget, given back at its end. */
        class Share final {
        public:
            /** Waits until there is room. */
            Share( MemoryBudget &budget, core::u64 bytes );

            Share( const Share & ) = delete;
            auto operator=( const Share & ) -> Share & = delete;

            ~Share();

        private:
            MemoryBudget &mBudget;
            core::u64 mBytes{};
        };

        explicit MemoryBudget( core::u64 bytes );

        MKT_NODISCARD auto GetBytes() const -> core::u64 { return mBytes; }

        /** What is given out right now. */
        MKT_NODISCARD auto GetUsedBytes() const -> core::u64;

    private:
        const core::u64 mBytes{};

        mutable std::mutex mMutex{};
        std::condition_variable mGivenBack{};
        core::u64 mUsed{};
    };
}// namespace mikoto::threading

#endif// MIKOTO_THREADING_MEMORY_BUDGET_HH
