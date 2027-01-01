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

#ifndef MIKOTO_EDITOR_APPLICATION_PHONE_RUNNER_HH
#define MIKOTO_EDITOR_APPLICATION_PHONE_RUNNER_HH

#include <filesystem>

#include <EASTL/string.h>

#include <Core/Core.hh>

namespace mikoto::editor {

    class BackgroundTasks;

    /**
     * Android's tool that talks to phones ( adb ): the one of Android Studio, or one on the path. Empty if there is none.
     * https://developer.android.com/tools/adb
     */
    MKT_NODISCARD auto FindPhoneTool() -> std::filesystem::path;

    /**
     * Installs a game on every phone that is connected, and starts it there, in the background.
     * @param package Its .apk.
     * @param id      What Android knows it by ( project::ExportSettings::mAndroidId ).
     * @param title   What the status bar says meanwhile.
     */
    auto RunOnPhones( BackgroundTasks &tasks, const std::filesystem::path &tool, const std::filesystem::path &package, const eastl::string &id, const eastl::string &title ) -> void;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_PHONE_RUNNER_HH
