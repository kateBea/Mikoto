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

#ifndef MIKOTO_RENDERER_PASSES_CRASH_TEST_HH
#define MIKOTO_RENDERER_PASSES_CRASH_TEST_HH

#include <Core/Types.hh>

namespace mikoto::renderer {

    /** Ways to lose the GPU on purpose, to try the crash reports. */
    enum class CrashTest : core::u32 {
        eNone,
        /** A shader that never ends: Windows resets the GPU after about two seconds. */
        eEndlessLoop,
        /** A shader that writes where no buffer is. */
        eInvalidAddress
    };

    /** Runs @p test with the next frame of every view. */
    auto RequestCrashTest( CrashTest test ) -> void;

    /** Adds the test's pass to every view; it stays off until one is requested. */
    auto RegisterCrashTests() -> void;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_PASSES_CRASH_TEST_HH
