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

#ifndef MIKOTO_LAYERS_EDITOR_DEBUGGING_HH
#define MIKOTO_LAYERS_EDITOR_DEBUGGING_HH

#include <filesystem>
#include <functional>
#include <string>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Platform/KeyCodes.hh>

#include <Application/DebugAdapter.hh>

#include <Layers/EditorContext.hh>

namespace mikoto::scripting {
    class LuaDebugger;
}

namespace mikoto::editor {

    /**
     * Debugs the game's Luau scripts while it runs in the editor: keeps the project's breakpoints, lets other programs
     * in ( DebugAdapter ), and shows where a script stands still. The Debugger panel and the script editor draw it.
     */
    class EditorDebugging final : public core::INonCopyable, public core::INonMoveable {
    public:
        /** Waits by running the editor's frames until @p isOver. */
        using WaitTask = std::function<void( const std::function<bool()> &isOver )>;

        /** While there is one, the game's scripts run and may stand still. At any other time they pass their breakpoints. */
        class Moment final : public core::INonCopyable, public core::INonMoveable {
        public:
            explicit Moment( EditorDebugging &debugging );
            ~Moment();

        private:
            EditorDebugging &mDebugging;
        };

    public:
        explicit EditorDebugging( EditorContext &context );

        auto Initialize( WaitTask wait ) -> void;
        auto Shutdown() -> void;

        /** Each frame, also while a script stands still. */
        auto Update() -> void;

        /** The keys of a debugger, while a script stands still. @returns True for one of them. */
        MKT_NODISCARD auto HandleKeyPressed( platform::KeyCode key, platform::ModKey modifiers, bool isRepeated ) -> bool;

    private:
        // [Internal usage]
        auto ApplySettings() -> void;

        /** Breakpoints belong to the project, and are kept in its work folder. */
        auto UpdateBreakpoints() -> void;
        auto LoadBreakpoints() -> void;
        auto SaveBreakpoints() -> void;
        MKT_NODISCARD auto GetBreakpointsFile() const -> std::filesystem::path;

        /** Brings the script to the front at the line where it stands. */
        auto ShowStop() -> void;
        auto ShowPanel() -> void;

    private:
        // [Internal constants]
        static constexpr core::u32 kLayoutFrames{ 6 }; // until another workspace is there

    private:
        EditorContext &mContext;
        scripting::LuaDebugger &mDebugger;
        DebugAdapter mAdapter;

        bool mCanStop{};
        bool mStopsAtErrors{ true };
        std::string mProblem{};

        std::filesystem::path mWorkFolder{};
        bool mHasChanges{};
        std::string mSavedText{};

        core::u64 mStopCount{};
        core::u32 mFramesToPanel{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_DEBUGGING_HH
