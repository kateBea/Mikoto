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

#include <Core/Time.hh>

namespace mikoto::core {

    auto Time::GetUnitString() const -> eastl::string_view {
        MKT_BEGIN_PROFILER();
        return GetUnitString( this->mUnit );
    }

    auto Time::Convert( TimeUnit unit ) const -> double {
        MKT_BEGIN_PROFILER();

        if ( unit == mUnit ) {
            return mValue;
        }

        return Convert( this->mUnit, unit, mValue );
    }

    auto Time::GetUnitString( TimeUnit unit ) -> eastl::string_view {
        MKT_BEGIN_PROFILER();

        switch ( unit ) {
            case TimeUnit::eSeconds:
                return "s";
            case TimeUnit::eMilliseconds:
                return "ms";
            case TimeUnit::eMicroseconds:
                return "us";
            case TimeUnit::eNanoseconds:
                return "ns";
        }

        return "Unknown";
    }

    auto Time::Convert( TimeUnit src, TimeUnit dst, double value ) -> double {
        MKT_BEGIN_PROFILER();
        // Convert source -> seconds
        double seconds{};

        switch ( src ) {
            case TimeUnit::eSeconds:
                seconds = value;
                break;
            case TimeUnit::eMilliseconds:
                seconds = value / 1'000.0;
                break;
            case TimeUnit::eMicroseconds:
                seconds = value / 1'000'000.0;
                break;
            case TimeUnit::eNanoseconds:
                seconds = value / 1'000'000'000.0;
                break;
        }

        // Convert seconds -> destination
        switch ( dst ) {
            case TimeUnit::eSeconds:
                return seconds;
            case TimeUnit::eMilliseconds:
                return seconds * 1'000.0;
            case TimeUnit::eMicroseconds:
                return seconds * 1'000'000.0;
            case TimeUnit::eNanoseconds:
                return seconds * 1'000'000'000.0;
        }

        return seconds;// fallback
    }

}
