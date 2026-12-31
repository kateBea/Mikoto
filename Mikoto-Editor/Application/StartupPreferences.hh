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

#ifndef MIKOTO_EDITOR_APPLICATION_STARTUP_PREFERENCES_HH
#define MIKOTO_EDITOR_APPLICATION_STARTUP_PREFERENCES_HH

#include <filesystem>

#include <EASTL/string.h>

#include <Core/Core.hh>

// The preferences that count before the editor's window opens. The Preferences panel writes them, with all others.
namespace mikoto::editor {

    /** Where the user's own files of the editor are. */
    MKT_NODISCARD auto GetUserDirectory() -> std::filesystem::path;

    MKT_NODISCARD auto GetPreferencesPath() -> std::filesystem::path;

    /** The graphics API picked in the preferences, as app-config.toml names it. Empty leaves the choice to that file. */
    MKT_NODISCARD auto ReadGraphicsApiPreference() -> eastl::string;

    /** Takes the picked graphics API back, for when the editor couldn't start with it. */
    auto ForgetGraphicsApiPreference() -> void;

    /** Has the editor ask again before it restarts for a project's graphics API, for when it couldn't start with that. */
    auto ForgetProjectApiRestart() -> void;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_STARTUP_PREFERENCES_HH
