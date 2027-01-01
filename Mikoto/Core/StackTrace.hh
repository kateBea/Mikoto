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

// Which calls led here, for messages about failures. On Android the system writes that itself, into the log that
// Android Studio and adb show.

#ifndef MIKOTO_CORE_STACK_TRACE_HH
#define MIKOTO_CORE_STACK_TRACE_HH

#include <string>

#include <Core/Platform.hh>

#if !defined( MIKOTO_PLATFORM_ANDROID )
#include <cpptrace/cpptrace.hpp>
#endif

namespace mikoto::core {

    inline auto PrintStackTrace() -> void {
#if !defined( MIKOTO_PLATFORM_ANDROID )
        cpptrace::generate_trace().print();
#endif
    }

    /** Empty where the system keeps it. */
    inline auto GetStackTrace() -> std::string {
#if defined( MIKOTO_PLATFORM_ANDROID )
        return {};
#else
        return cpptrace::generate_trace().to_string();
#endif
    }
}// namespace mikoto::core

#endif// MIKOTO_CORE_STACK_TRACE_HH
