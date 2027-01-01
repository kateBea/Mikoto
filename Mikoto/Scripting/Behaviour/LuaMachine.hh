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

#ifndef MIKOTO_SCRIPTING_LUA_MACHINE_HH
#define MIKOTO_SCRIPTING_LUA_MACHINE_HH

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scripting/Api/LuaState.hh>

namespace mikoto::scripting {

    class LuaDebugger;

    /** How a script's functions run. */
    struct LuaExecutionInfo {
        // Marked "--!native".
        bool mWantsNative{};
        bool mIsNative{};

        /** Why a marked script, or some functions of it, stay in the interpreter. */
        std::string mReason{};
    };

    /**
     * A Luau virtual machine with the scripting API: compiles scripts, runs each in globals of its
     * own, and stops one that never ends.
     *
     * The bytecode interpreter runs every script; one that starts with "--!native" is compiled to
     * machine code where the processor is supported.
     * https://luau.org/sandbox https://luau.org/performance
     */
    class LuaMachine final {
    public:
        /**
         * @param timeLimit Seconds one call into Lua may take before it is stopped with an error;
         *        0 for no limit.
         */
        explicit LuaMachine( core::f32 timeLimit );

        DISABLE_COPY_AND_MOVE_FOR( LuaMachine );

        /** Makes the globals so far read-only and shared. Scripts run after this. */
        auto Seal() -> void;

        /** What owns the machine, for C functions that only get the state. */
        auto SetOwner( void *owner ) -> void;

        /**
         * Compiles @p source and leaves its function on the stack, in the shared globals.
         * @param[out] error Why it does not compile, with its line.
         */
        auto Load( const std::string &source, const std::string &name, std::string &error ) -> bool;

        /** Lets the debugger stop its scripts ( LuaDebugger::Attach ). Before any of them runs. */
        auto SetDebugger( LuaDebugger *debugger ) -> void;

        /** The call that runs gets its full time again. */
        auto RestartTimeLimit() -> void;

        /**
         * Compiles and runs @p source in new globals, and leaves what it returned on the stack.
         * @param file Where the source is, for the debugger.
         * @param[out] results How many values that is.
         */
        auto Run( const std::string &source, const std::string &name, const std::string &file, int &results, LuaExecutionInfo &execution, std::string &error ) -> bool;

        /** How @p source would run, without running it; nothing for a file that does not compile. */
        MKT_NODISCARD auto Inspect( const std::string &source ) -> LuaExecutionInfo;

        /** As Run, in the globals the previous console run left: a variable stays for the next. */
        auto RunConsole( const std::string &source, int &results, std::string &error ) -> bool;

        /**
         * Calls the function below its @p arguments on the stack. The results stay there; after an
         * error nothing does.
         */
        auto Call( int arguments, int results, std::string &error ) -> bool;

        MKT_NODISCARD auto GetState() const -> lua_State *;

        /** The owner of the machine @p lua belongs to. */
        template<typename Owner>
        MKT_NODISCARD static auto GetOwner( lua_State *lua ) -> Owner * {
            return static_cast<Owner *>( static_cast<LuaMachine *>( lua_callbacks( lua )->userdata )->mOwner );
        }

        ~LuaMachine();

    private:
        // [Internal types]
        using Clock = std::chrono::steady_clock;

        // One call from the engine into Lua; calls nest.
        class CallScope;

    private:
        // [Internal constants]
        static constexpr std::chrono::milliseconds kWatchInterval{ 100 };

    private:
        // [Internal usage]
        auto Watch() -> void;
        auto RunOn( lua_State *thread, const std::string &source, const std::string &name, const std::string &file, int &results, LuaExecutionInfo &execution, std::string &error ) -> bool;
        /** Calls as lua_pcall does, with the debugger at errors. */
        auto ProtectedCall( lua_State *thread, int arguments, int results ) -> int;
        auto CompileNative( lua_State *thread, const std::string &source, LuaExecutionInfo &execution ) const -> void;

        static auto OnInterrupt( lua_State *lua, int collecting ) -> void;
        MKT_NODISCARD static auto GetTicks() -> core::i64;
        MKT_NODISCARD static auto TakeError( lua_State *lua ) -> std::string;

    private:
        lua_State *mState{};
        void *mOwner{};
        bool mHasNative{};
        LuaDebugger *mDebugger{};
        api::LuaReference mConsole{};

        // The time limit. The watcher sets Luau's interrupt when a call is over it, so running
        // scripts cost nothing extra.
        core::i64 mLimit{};
        core::u32 mDepth{};
        std::atomic<core::i64> mStarted{};
        std::mutex mWatchMutex{};
        std::condition_variable mWatchCondition{};
        bool mStopWatching{};
        std::thread mWatcher{};
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_LUA_MACHINE_HH
