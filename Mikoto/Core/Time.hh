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

#ifndef MIKOTO_CORE_TIME_HH
#define MIKOTO_CORE_TIME_HH

#include <EASTL/string_view.h>

#include <Core/Core.hh>

namespace mikoto::core {

    /** What a duration is counted in. */
    enum class TimeUnit {
        eSeconds,
        eMilliseconds,
        eMicroseconds,
        eNanoseconds,
    };

    /** A duration with its unit. */
    struct Time {
    public:
        MKT_NODISCARD auto GetUnitString() const -> eastl::string_view;
        MKT_NODISCARD auto Convert( TimeUnit unit = TimeUnit::eSeconds) const -> double;

        MKT_NODISCARD static auto GetUnitString(TimeUnit unit) -> eastl::string_view;

    public:
        double mValue{};
        TimeUnit mUnit{ TimeUnit::eSeconds };

    private:
        // [Internal usage]
        MKT_NODISCARD static auto Convert( TimeUnit src, TimeUnit dst, double value ) -> double;
    };

}

#endif// MIKOTO_CORE_TIME_HH
