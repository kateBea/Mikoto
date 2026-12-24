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

#ifndef MIKOTO_PANELS_RUNTIME_CONSOLE_PANEL_HH
#define MIKOTO_PANELS_RUNTIME_CONSOLE_PANEL_HH

#include <EASTL/array.h>
#include <EASTL/deque.h>
#include <EASTL/map.h>
#include <imgui.h>

#include <Engine/RuntimeConsole.hh>
#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Runtime Console panel is made with. */
    struct RuntimeConsolePanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Messages of the engine and of scripts, and a command line. */
    class RuntimeConsolePanel final : public Panel {
    public:
        explicit RuntimeConsolePanel( const RuntimeConsolePanelCreateInfo& info );

        auto FocusCommandInput() -> void;
        auto OnRender( float timeStep ) -> void override;

        ~RuntimeConsolePanel() override = default;

    private:
        // [Internal types]
        struct DisplayLine {
            core::u64 mEntryID{};
            core::usize mOffset{};
            core::usize mLength{};
        };

        struct MeasuredLine {
            core::usize mOffset{};
            core::usize mLength{};
        };

        struct CachedLog {
            engine::ConsoleLogEntry mEntry{};
            eastl::vector<MeasuredLine> mLines{};
            eastl::string mCopyText{};
            eastl::string mThreadText{};
            core::f32 mWidth{};
        };

        struct SourceFilter {
            core::usize mCount{};
            bool mEnabled{ true };
        };

        struct WidthCandidate {
            core::u64 mEntryID{};
            core::f32 mWidth{};
        };

    private:
        // [Internal usage]
        auto DrawToolbar() -> bool;
        auto ClearConsole() -> void;
        auto ResetFilters() -> void;
        auto DrawStatusBar() -> void;
        auto DrawCommandBar() -> void;
        auto ExportVisibleLogs() -> void;
        auto DrawMessageDetails() -> void;
        auto DrawLogBody( bool rebuild ) -> void;
        auto MeasureLog( CachedLog& log ) -> void;
        auto UpdateLogCache( bool rebuild ) -> void;
        auto AppendDisplayLines( const CachedLog& log ) -> void;
        auto SetCommandInput( eastl::string_view command ) -> void;
        auto CommandInputCallback( ImGuiInputTextCallbackData& data ) -> int;
        auto DrawLogLine( const CachedLog& log, const DisplayLine& line ) -> void;
        auto DrawCommandHistory( const ImVec2& buttonMin, const ImVec2& buttonMax ) -> void;
        auto DrawAvailableCommands( const ImVec2& buttonMin, const ImVec2& buttonMax ) -> void;

        MKT_NODISCARD auto GetPrefixWidth() const -> core::f32;
        MKT_NODISCARD auto GetVisibleText() const -> eastl::string;
        MKT_NODISCARD auto IsLogVisible( const CachedLog& log ) const -> bool;

    private:
        EditorState *mState{};

        bool mScrollToBottom{ false };
        bool mAutoScroll{ true };
        bool mWasAtBottom{ true };
        bool mPaused{};

        // Requests for the next frame.
        bool mFocusCommandInput{};
        bool mFocusSearch{};

        // What a line shows.
        bool mWrapText{};
        bool mShowTimestamps{ true };
        bool mShowSources{ true };
        bool mShowThreadIDs{};

        bool mFiltersDirty{};

        // Requests from the toolbar and the context menu.
        bool mCopyVisibleRequested{};
        bool mExportRequested{};
        bool mOpenMessageDetails{};

        // Whether sources seen for the first time are shown.
        bool mNewSourcesEnabled{ true };

        bool mCompactMetadata{};
        bool mMinimalMetadata{};

        // Search fields.
        ImGuiTextFilter mTextFilter{};
        ImGuiTextFilter mHistoryFilter{};
        ImGuiTextFilter mCommandFilter{};

        // Requests to focus them.
        bool mFocusHistoryFilter{};
        bool mFocusCommandFilter{};

        // What the log shows.
        eastl::array<bool, 4> mShowLevels{ true, true, true, true };
        eastl::map<eastl::string, SourceFilter> mSources{};

        core::u64 mNextLogID{};
        eastl::vector<engine::ConsoleLogEntry> mIncomingLogs{};
        eastl::deque<CachedLog> mLogs{};
        eastl::deque<DisplayLine> mDisplayLines{};
        eastl::deque<WidthCandidate> mWidthCandidates{};

        eastl::array<char, 256> mCommandInput{};
        eastl::vector<eastl::string> mCommandHistory{};
        eastl::string mCommandDraft{};
        core::i32 mHistoryPosition{ -1 };

        eastl::array<core::usize, 4> mLevelCounts{};
        core::usize mVisibleMessageCount{};
        engine::ConsoleLogEntry mSelectedEntry{};
        eastl::string mSelectedText{};

        ImFont* mLogFont{};
        core::f32 mLogFontSize{};
        core::f32 mContentWidth{};
        core::f32 mWrapWidth{};
        core::f32 mMeasuredWrapWidth{ -1.0f };
    };
}

#endif// MIKOTO_PANELS_RUNTIME_CONSOLE_PANEL_HH

