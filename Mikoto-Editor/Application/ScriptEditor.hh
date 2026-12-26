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

#ifndef MIKOTO_APPLICATION_SCRIPT_EDITOR_HH
#define MIKOTO_APPLICATION_SCRIPT_EDITOR_HH

#include <EASTL/functional.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <ImGui/TextEditor.hh>

namespace mikoto::editor {

    struct EditorState;

    /** A window that edits the project's scripts, one tab for each. */
    class ScriptEditor final {
    public:
        explicit ScriptEditor( EditorState &state );

        /** Opens the script in a tab, or goes to the one it has. */
        auto Open( const filesystem::Path &path ) -> void;

        auto Draw() -> void;

        /** Closes every script without asking: what isn't saved is lost. */
        auto CloseAll() -> void;

        /**
         * Asks whether to save the changed scripts.
         * @param next Called once they are saved or their changes given up, and not when the user cancels.
         * @return False when nothing is unsaved: then it doesn't ask, nor call @p next.
         */
        auto AskToSave( eastl::function<void()> next ) -> bool;

        MKT_NODISCARD auto IsShowing( const filesystem::Path &path ) const -> bool;

        MKT_NODISCARD static auto GetLanguage( const filesystem::Path &path ) -> imgui::TextLanguage;

    private:
        // [Internal types]

        // A function or type of a script, and its line counted from 0.
        struct Symbol {
            eastl::string mName{};
            core::i32 mLine{};
        };

        // What the last build says about a line, counted from 0.
        struct Problem {
            eastl::string mMessage{};
            core::i32 mLine{};
            bool mIsError{};
        };

        struct Document {
            filesystem::Path mPath{};
            imgui::TextEditor mText{};

            // The file as last read or written, and its text as mText returns it.
            eastl::string mFileContents{};
            eastl::string mSavedText{};

            eastl::vector<Symbol> mSymbols{};
            eastl::vector<Problem> mProblems{};

            // Of the text mSymbols belongs to, and of the build mProblems comes from.
            core::u64 mRevision{ eastl::numeric_limits<core::u64>::max() };
            core::u64 mBuild{ eastl::numeric_limits<core::u64>::max() };

            bool mIsUnsaved{};
            bool mIsMissing{};
            bool mChangedOnDisk{}; /**< While it has unsaved changes. */
            bool mHasCarriageReturns{};
            bool mUsesSpaces{};
        };

    private:
        // [Internal usage]
        auto DrawTabs() -> void;
        auto DrawTabMenu( const Document &document ) -> void;
        auto DrawTools( Document &document ) -> void;
        auto DrawNotice( Document &document ) -> void;
        auto DrawSymbols( Document &document ) -> void;
        auto DrawOptions() -> void;
        auto DrawTextMenu( Document &document ) -> void;
        auto DrawStatus( Document &document ) -> void;
        auto DrawProblems( Document &document ) -> void;
        auto DrawGoToLine( Document &document ) -> void;
        auto DrawSavePrompt() -> void;

        auto HandleShortcuts( Document &document ) -> void;
        auto ApplySettings( Document &document ) -> void;

        // Bring a document up to date with its file, its text and the last build.
        auto RefreshFile( Document &document ) -> void;
        auto RefreshText( Document &document ) -> void;
        auto RefreshProblems( Document &document ) -> void;
        auto RefreshShaderProblems( Document &document ) -> void;

        // Marks their lines.
        auto ShowProblems( Document &document ) -> void;

        auto SetContents( Document &document, const eastl::string &contents ) -> void;
        auto Save( Document &document ) -> bool;
        auto RequestClose( const eastl::vector<filesystem::Path> &paths ) -> void;
        auto Close( const eastl::vector<filesystem::Path> &paths ) -> void;
        auto Ask( const eastl::vector<filesystem::Path> &paths, eastl::function<void()> next ) -> bool;

        MKT_NODISCARD auto Find( const filesystem::Path &path ) const -> Document *;

        /** The functions and types of @p text, by its lines and not by a parser: enough to jump to them. */
        MKT_NODISCARD static auto FindSymbols( eastl::string_view text, imgui::TextLanguage language ) -> eastl::vector<Symbol>;

        /** What @p output, a build's, says about the script at @p path. */
        MKT_NODISCARD static auto FindProblems( eastl::string_view output, const filesystem::Path &path, bool succeeded ) -> eastl::vector<Problem>;

    private:
        EditorState *mState{};

        eastl::vector<eastl::unique_ptr<Document>> mDocuments{};
        Document *mActive{};
        Document *mSelectNext{}; /**< The tab to go to in the next frame. */
        eastl::vector<filesystem::Path> mClosing{}; /**< The tabs to close in the next frame. */

        bool mIsOpen{};
        bool mTakesFocus{};

        bool mOpensGoToLine{};
        core::i32 mGoToLine{};

        // The changed scripts the user is asked about, and what follows.
        eastl::vector<filesystem::Path> mAsked{};
        eastl::function<void()> mAfterAsking{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_SCRIPT_EDITOR_HH
