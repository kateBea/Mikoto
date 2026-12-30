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

#ifndef MIKOTO_PLATFORM_PROGRAM_HH
#define MIKOTO_PLATFORM_PROGRAM_HH

#include <string>
#include <utility>
#include <vector>

#include <Core/Core.hh>

namespace mikoto::platform {

    /** A program to run, with its arguments kept apart from any shell. All text is UTF-8. */
    struct ProgramCall {
        std::vector<std::string> mArguments{}; /**< the program comes first */
        std::string mInput{};                  /**< what it reads from its standard input */

        /** Of its environment, besides the ones that Mikoto itself has. */
        std::vector<std::pair<std::string, std::string>> mVariables{};

        /** Whether the output also has what it prints as errors; off for programs whose output is data. */
        bool mKeepsErrors{ true };
    };

    /** How a program ended. */
    struct ProgramResult {
        bool mIsStarted{};
        int mExitCode{};
        std::string mOutput{}; /**< or why it couldn't start */

        MKT_NODISCARD auto IsSuccess() const -> bool;
    };

    /**
     * Runs a program to its end, without a console window. It blocks, so it belongs on a worker.
     * https://wiki.libsdl.org/SDL3/SDL_CreateProcessWithProperties
     */
    MKT_NODISCARD auto RunProgram( const ProgramCall &call ) -> ProgramResult;

}// namespace mikoto::platform

#endif// MIKOTO_PLATFORM_PROGRAM_HH
