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

#ifndef MIKOTO_PANELS_DEBUGGER_PANEL_HH
#define MIKOTO_PANELS_DEBUGGER_PANEL_HH

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scripting/Behaviour/LuaDebugger.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Debugger panel is made with. */
    struct DebuggerPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /**
     * The debugger for Luau scripts ( scripting::LuaDebugger ): lets a script that stands still go on, step by step or
     * at once, and shows its variables, who called it, and the project's breakpoints.
     */
    class DebuggerPanel final : public Panel {
    public:
        explicit DebuggerPanel( const DebuggerPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]

        // A variable, and what is in it once somebody opened it.
        struct Row {
            scripting::LuaVariable mVariable{};
            std::string mPath{}; /**< the names that lead to it */
            bool mHasChanged{};
            std::vector<Row> mRows{};
        };

    private:
        // [Internal usage]
        auto DrawControls() -> void;
        auto DrawVariables() -> void;
        auto DrawRow( Row &row ) -> void;
        auto DrawCalls() -> void;
        auto DrawBreakpoints() -> void;

        /** Reads the variables again after every stop, and for another call. */
        auto Refresh() -> void;
        MKT_NODISCARD auto MakeRows( std::vector<scripting::LuaVariable> variables, const std::string &path ) -> std::vector<Row>;

        /** The text of a script's line, counted from 1. */
        MKT_NODISCARD auto GetLineText( const std::string &file, core::i32 line ) -> const std::string &;

    private:
        EditorState *mState{};
        scripting::LuaDebugger &mDebugger;

        std::vector<Row> mRows{};
        core::u64 mStopCount{};
        core::usize mCall{};
        std::string mFunction{};

        // By path: what is open, and what each was worth the last time, to show what a step changed.
        std::set<std::string> mOpen{};
        std::map<std::string, std::string> mValues{};
        std::map<std::string, std::string> mOldValues{};

        std::map<std::pair<std::string, core::i32>, std::string> mLineTexts{};
        double mNextTexts{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_DEBUGGER_PANEL_HH
