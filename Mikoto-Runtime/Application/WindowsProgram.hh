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

#ifndef MIKOTO_RUNTIME_WINDOWS_PROGRAM_HH
#define MIKOTO_RUNTIME_WINDOWS_PROGRAM_HH

#include <filesystem>

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>

#include <Application/GameIcon.hh>

namespace mikoto::runtime {

    /** What Windows shows of a program. */
    struct ProgramDescription {
        eastl::string mName{};
        eastl::string mVersion{}; /**< such as "0.1.0"; words in it are only shown */
        eastl::string mFile{};    /**< the program's own name, such as "Onikiri.exe" */
        eastl::vector<IconPicture> mIcon{}; /**< empty for the one it has */
    };

    /**
     * Writes a name, a version and an icon into a finished program for 64-bit Windows, on any system. What else it
     * brings, such as its manifest, stays.
     *
     * The resources go into a new section at the end of the file:
     * https://learn.microsoft.com/windows/win32/debug/pe-format#the-rsrc-section
     * https://learn.microsoft.com/windows/win32/menurc/vs-versioninfo
     */
    auto DescribeWindowsProgram( const std::filesystem::path &program, const ProgramDescription &description ) -> void;

    /** Keeps Windows from opening a console for it: a game has a window of its own. */
    auto MarkAsWindowed( const std::filesystem::path &program ) -> void;
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_WINDOWS_PROGRAM_HH
