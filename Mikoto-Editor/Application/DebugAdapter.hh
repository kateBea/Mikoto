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

#ifndef MIKOTO_EDITOR_APPLICATION_DEBUG_ADAPTER_HH
#define MIKOTO_EDITOR_APPLICATION_DEBUG_ADAPTER_HH

#include <functional>
#include <map>
#include <string>
#include <vector>

#include <EASTL/unique_ptr.h>

#include <nlohmann/json.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scripting {
    class LuaDebugger;
    enum class LuaResume : core::u8;
}// namespace mikoto::scripting

namespace mikoto::editor {

    /**
     * Lets VS Code and its like debug Luau scripts in the editor, with the Debug Adapter Protocol: JSON messages over a
     * port, which only programs on this computer can reach. It has no debugger of its own, it asks LuaDebugger.
     * https://microsoft.github.io/debug-adapter-protocol/specification
     */
    class DebugAdapter final : public core::INonCopyable, public core::INonMoveable {
    public:
        explicit DebugAdapter( scripting::LuaDebugger &debugger );

        /** Listens at this port, or at none with 0. Does nothing while it listens there already. */
        auto SetPort( core::u16 port ) -> void;

        /** Answers what came in. Every frame, also while a script stands still. */
        auto Update() -> void;

        MKT_NODISCARD auto IsConnected() const -> bool;
        /** Why it can't listen; empty when all is well. */
        MKT_NODISCARD auto GetProblem() const -> const std::string &;

        ~DebugAdapter();

    private:
        // [Internal types]
        class Connection;
        using Json = nlohmann::json;
        using Handler = Json ( DebugAdapter::* )( const Json &arguments );

    private:
        // [Internal usage]
        auto Answer( const Json &request ) -> void;
        auto Send( Json message ) -> void;
        auto SendEvent( const std::string &name, Json body = Json::object() ) -> void;

        /** Tells the client when a script stops or goes on, and when a breakpoint finds its line. */
        auto TellChanges() -> void;
        auto GoOn( scripting::LuaResume how ) -> void;
        auto Forget() -> void;

        // One for each request; what they return is its body. They throw what the client should show.
        MKT_NODISCARD auto OnInitialize( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnNothing( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnSetBreakpoints( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnSetExceptionBreakpoints( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnThreads( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnStackTrace( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnScopes( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnVariables( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnEvaluate( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnContinue( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnNext( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnStepIn( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnStepOut( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnPause( const Json &arguments ) -> Json;
        MKT_NODISCARD auto OnDisconnect( const Json &arguments ) -> Json;

        MKT_NODISCARD static auto GetHandlers() -> const std::map<std::string, Handler> &;
        /** The number of a breakpoint for the client, which stays the same while it is there. */
        MKT_NODISCARD auto GetBreakpointId( const std::string &file, core::i32 line ) -> core::u32;

    private:
        scripting::LuaDebugger &mDebugger;
        eastl::unique_ptr<Connection> mConnection{};
        core::u16 mPort{};
        std::string mProblem{};

        bool mIsInitialized{};
        core::u32 mSequence{};
        core::i32 mFirstLine{ 1 }; /**< how the client counts lines */
        bool mWasStopped{};
        core::u64 mStopCount{};

        // By "file:line", with the place that the client knows.
        struct KnownBreakpoint {
            core::u32 mId{};
            std::string mFile{};
            core::i32 mLine{};
            core::i32 mPlace{};
        };

        std::map<std::string, KnownBreakpoint> mBreakpoints{};
        core::u32 mNextBreakpoint{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_DEBUG_ADAPTER_HH
