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


#include <system_error>

#include <imgui.h>

#include <EASTL/iterator.h>

#include <Core/String.hh>

#include <Filesystem/File.hh>

#include <Application/MarkdownView.hh>
#include <Application/MarkdownViewer.hh>

namespace mikoto::editor {

    static constexpr ImVec2 kFirstSize{ 720.0f, 640.0f };

    // How often it looks whether the file changed.
    static constexpr std::chrono::milliseconds kLookInterval{ 500 };

    auto MarkdownViewer::Open( const filesystem::Path &path ) -> void {
        mPath = path;
        mOpen = true;
        mFocus = true;
        Load();
    }

    auto MarkdownViewer::Load() -> void {
        std::error_code error{};
        mWriteTime = std::filesystem::last_write_time( mPath.GetPathTyped<std::filesystem::path>(), error );
        mText = mPath.IsFile() ? filesystem::FileHandle::New( mPath )->GetContentsString() : eastl::string{};
    }

    auto MarkdownViewer::ReloadIfChanged() -> void {
        const auto now{ std::chrono::steady_clock::now() };

        if ( now - mLastLook < kLookInterval ) {
            return;
        }

        mLastLook = now;
        std::error_code error{};

        if ( const auto time{ std::filesystem::last_write_time( mPath.GetPathTyped<std::filesystem::path>(), error ) }; !error && time != mWriteTime ) {
            Load();
        }
    }

    auto MarkdownViewer::Draw() -> void {
        if ( !mOpen ) {
            return;
        }

        ReloadIfChanged();

        if ( mFocus ) {
            ImGui::SetNextWindowFocus();
            mFocus = false;
        }

        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );
        const auto title{ string::Format( "{}###MarkdownViewer", mPath.GetFilename() ) };

        if ( ImGui::Begin( title.c_str(), &mOpen ) ) {
            markdown::Draw( mText );
        }

        ImGui::End();
    }
}// namespace mikoto::editor
