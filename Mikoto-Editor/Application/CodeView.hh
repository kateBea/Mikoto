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

#ifndef MIKOTO_EDITOR_APPLICATION_CODE_VIEW_HH
#define MIKOTO_EDITOR_APPLICATION_CODE_VIEW_HH

#include <filesystem>

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <ImGui/TextEditor.hh>

#include <Application/CodeSymbols.hh>
#include <Application/EditorState.hh>

namespace mikoto::editor {
    using CodeSettings = EditorState::ScriptEditorSettings;

    // What the script editor and the view below have in common.

    /** Fills a menu with the functions and types of a text. Picking one goes there. */
    auto DrawCodeSymbols( eastl::span<const CodeSymbol> symbols, imgui::TextEditor &text ) -> void;

    /** Fills a menu with how code looks: wrapping, folding, size and colors. */
    auto DrawCodeOptions( CodeSettings &settings ) -> void;

    auto ApplyCodeSettings( const CodeSettings &settings, imgui::TextEditor &text ) -> void;

    /** Ctrl and the wheel over the current window. */
    auto ScaleCodeByWheel( CodeSettings &settings ) -> void;

    /** Asks for the line to go to. */
    class GoToLinePrompt final {
    public:
        auto Open() -> void;

        /** Goes in the bottom right corner of the current window. */
        auto Draw( imgui::TextEditor &text ) -> void;

    private:
        bool mOpens{};
        core::i32 mLine{};
    };

    /** The place that a view marks. */
    struct CodePlace {
        core::u32 mLine{}; /**< from 1; zero looks for the function */
        eastl::string mFunction{};

        auto operator==( const CodePlace & ) const -> bool = default;
    };

    /** A source file to look at: with the tools of the script editor, but nothing can be changed. */
    class CodeView final {
    public:
        CodeView();

        /** Shows a file with a line marked. The same file and place again change nothing. */
        auto Show( const filesystem::Path &path, const CodePlace &place ) -> void;

        /** Fills the rest of the current window. */
        auto Draw( EditorState &state ) -> void;

    private:
        // [Internal usage]
        auto Read() -> void;
        auto Mark() -> void;
        auto Refresh() -> void;
        auto DrawTools( EditorState &state ) -> void;
        auto DrawStatus() -> void;
        auto DrawTextMenu() -> void;
        auto HandleShortcuts( EditorState &state ) -> void;

    private:
        imgui::TextEditor mText{};
        eastl::vector<CodeSymbol> mSymbols{};
        GoToLinePrompt mGoToLine{};

        filesystem::Path mPath{};
        CodePlace mPlace{};
        core::u32 mMarkedLine{}; /**< from 1; zero without one */
        bool mIsMissing{};

        // Somebody may be changing the file meanwhile.
        std::filesystem::file_time_type mWritten{};
        core::f64 mNextLook{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_CODE_VIEW_HH
