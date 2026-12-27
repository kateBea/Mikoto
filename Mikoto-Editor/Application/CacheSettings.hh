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

#ifndef MIKOTO_EDITOR_CACHE_SETTINGS_HH
#define MIKOTO_EDITOR_CACHE_SETTINGS_HH

#include <chrono>

#include <EASTL/shared_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /**
     * Preferences > Cache: what the open project and the engine have cached, with a button to clear
     * each kind that is rebuilt on its own, the size limit, and the memory for making clusters.
     */
    class CacheSettings final {
    public:
        /**
         * @param limitGigabytes The limit per project, edited in place; zero for none.
         * @param memoryGigabytes What imports may use, edited in place; zero for a share of what is free.
         * @return Whether one of them changed.
         */
        MKT_NODISCARD auto Draw( core::u32 &limitGigabytes, core::u32 &memoryGigabytes ) -> bool;

    private:
        // [Internal types]
        struct Report;

    private:
        // [Internal usage]

        /** Measures every folder on a worker. */
        auto Refresh() -> void;

    private:
        // Filled by a worker, which keeps it alive past this object.
        eastl::shared_ptr<Report> mReport{};
        std::chrono::steady_clock::time_point mMeasured{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_CACHE_SETTINGS_HH
