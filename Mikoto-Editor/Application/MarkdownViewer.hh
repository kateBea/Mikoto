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


#ifndef MIKOTO_EDITOR_APPLICATION_MARKDOWN_VIEWER_HH
#define MIKOTO_EDITOR_APPLICATION_MARKDOWN_VIEWER_HH

#include <EASTL/string.h>

#include <chrono>
#include <filesystem>

#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** A window that shows a Markdown file, and shows it again when it is saved ( double-click in the Content Browser ). */
    class MarkdownViewer final {
    public:
        auto Open( const filesystem::Path &path ) -> void;

        /** Draws the window while a file is open. */
        auto Draw() -> void;

    private:
        // [Internal usage]
        auto Load() -> void;
        auto ReloadIfChanged() -> void;

    private:
        filesystem::Path mPath{};
        eastl::string mText{};
        std::filesystem::file_time_type mWriteTime{};
        std::chrono::steady_clock::time_point mLastLook{};
        bool mOpen{};
        bool mFocus{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_MARKDOWN_VIEWER_HH
