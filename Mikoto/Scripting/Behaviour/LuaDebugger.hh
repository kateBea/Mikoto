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

#ifndef MIKOTO_SCRIPTING_LUA_DEBUGGER_HH
#define MIKOTO_SCRIPTING_LUA_DEBUGGER_HH

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scripting/Api/LuaState.hh>

namespace mikoto::scripting {

    class LuaMachine;

    /** Why a script stands still. */
    enum class LuaStopReason : core::u8 {
        eBreakpoint,
        eStep,
        ePause,
        eError, /**< one that nobody catches */
    };

    /** How a script goes on. */
    enum class LuaResume : core::u8 {
        eContinue,
        eStepOver,
        eStepInto,
        eStepOut,
    };

    /** A place where scripts stop. */
    struct LuaBreakpoint {
        core::i32 mLine{};  /**< from 1, where somebody put it */
        core::i32 mPlace{}; /**< the next line with code, where it really stops; 0 until a script with it is loaded */
    };

    /** A function that is running, the innermost first. */
    struct LuaFrame {
        std::string mFunction{};
        std::string mFile{}; /**< its whole path; empty for the engine's own functions */
        core::i32 mLine{};
        core::i32 mLevel{}; /**< in Luau's stack */
    };

    struct LuaVariable {
        std::string mName{};
        std::string mValue{};
        std::string mType{};
        core::u32 mChildren{}; /**< for GetChildren; 0 when there is nothing in it */
    };

    /** Where a script stands still. */
    struct LuaStop {
        LuaStopReason mReason{};
        std::string mMessage{}; /**< the error */
        std::string mWhere{};   /**< whose script it is, such as an actor's name */
        std::vector<LuaFrame> mFrames{};
    };

    /** What a table or an object is called, and which of its members can't be found by going through it. */
    struct LuaDescription {
        std::string mText{};
        std::vector<std::string> mMembers{};
        std::string mHidden{}; /**< a member of the engine */
    };

    /** The program around the scripts. */
    struct LuaDebugHost {
        /** Whether this is a moment in which everything can wait. A breakpoint is passed otherwise. */
        std::function<bool()> mCanStop{};

        /** Runs frames while a script stands still, until @p isOver says that somebody let it go on. */
        std::function<void( const std::function<bool()> &isOver )> mWait{};
    };

    /**
     * Stops Luau scripts at breakpoints, at errors and step by step, and reads their variables.
     *
     * A script stops in the middle of whatever called it. So it stays on the stack, and the host's frames run on top of
     * it ( LuaDebugHost ): the world stands still, and the host keeps others from changing it meanwhile.
     *
     * There is one for all machines that were attached. Everything happens on the thread that runs the scripts.
     * In Luau's lua.h: lua_breakpoint, lua_getlocal, lua_Callbacks.
     */
    class LuaDebugger final : public core::INonCopyable, public core::INonMoveable {
    public:
        MKT_NODISCARD static auto Get() -> LuaDebugger &;

        // ---- What the host does

        auto SetHost( LuaDebugHost host ) -> void;

        /** Called after every change of the breakpoints. */
        auto AddOnChanged( std::function<void()> listener ) -> void;

        // ---- Breakpoints

        /** All breakpoints of a file, instead of the ones it had. */
        auto SetBreakpoints( const std::string &path, const std::vector<core::i32> &lines ) -> void;
        auto ToggleBreakpoint( const std::string &file, core::i32 line ) -> void;
        auto ClearBreakpoints() -> void;

        MKT_NODISCARD auto GetBreakpoints( const std::string &file ) const -> const std::vector<LuaBreakpoint> &;
        /** Of every file, by its path. */
        MKT_NODISCARD auto GetBreakpoints() const -> const std::map<std::string, std::vector<LuaBreakpoint>> &;

        auto SetStopsAtErrors( bool isWanted ) -> void;
        MKT_NODISCARD auto StopsAtErrors() const -> bool;

        /** Somebody looks, with the editor's window or over a port: only then do errors stop scripts. */
        auto SetWatched( std::string_view who, bool isWatched ) -> void;

        // ---- While the game runs

        /** Stops at the next line that any script runs. */
        auto Pause() -> void;

        /** Lets a script that stands still go on, and stops no more until Arm: the game is about to end. */
        auto Release() -> void;
        auto Arm() -> void;

        // ---- While a script stands still, until Resume

        MKT_NODISCARD auto IsStopped() const -> bool;
        /** Nothing while no script stands still. */
        MKT_NODISCARD auto GetStop() const -> const LuaStop *;
        /** What a file is called here, whoever names it: with forward slashes, and a drive in upper case. */
        MKT_NODISCARD static auto NormalizeFile( std::string_view file ) -> std::string;

        /** Another number for every stop. */
        MKT_NODISCARD auto GetStopCount() const -> core::u64;

        auto Resume( LuaResume how ) -> void;

        /** The local variables of a frame, then those it uses from outside. */
        MKT_NODISCARD auto GetVariables( core::usize frame ) -> std::vector<LuaVariable>;
        /** What is in a table or an object. */
        MKT_NODISCARD auto GetChildren( core::u32 reference ) -> std::vector<LuaVariable>;
        /** What an expression is worth in a frame, or why it isn't ( mType is empty then ). */
        MKT_NODISCARD auto Evaluate( core::usize frame, const std::string &expression ) -> LuaVariable;

        // ---- What machines do

        /** @param where Names whose script runs, such as an actor; asked when it stops. */
        auto Attach( LuaMachine &machine, std::function<LuaDescription( lua_State *lua, int index )> describe ) -> void;
        auto Detach( const LuaMachine &machine ) -> void;

        /** A script was loaded: its function is on top of the stack, and breakpoints go into it. */
        auto OnLoaded( LuaMachine &machine, lua_State *lua, const std::string &chunk, const std::string &path ) -> void;

        /** The outermost call of a machine ended. */
        auto OnCallEnded( LuaMachine &machine ) -> void;

        /** Whether scripts are compiled so that they can be followed line by line. */
        MKT_NODISCARD auto IsArmed() const -> bool;

        /** A handler for lua_pcall, which stops where the error is. */
        static auto OnError( lua_State *lua ) -> int;

        /** An error in a coroutine that was resumed: its stack is still there. */
        auto OnCoroutineError( lua_State *coroutine, const std::string &message ) -> void;

    private:
        // [Internal types]
        struct Script {
            std::string mChunk{};
            std::string mFile{};
            api::LuaReference mFunction{};
        };

        struct Machine {
            LuaMachine *mMachine{};
            std::function<LuaDescription( lua_State *lua, int index )> mDescribe{};
            std::vector<Script> mScripts{};
        };

        struct Step {
            LuaResume mKind{ LuaResume::eContinue };
            lua_State *mThread{};
            api::LuaReference mKeepsThread{};
            core::i32 mDepth{};
            core::i32 mLine{};
            bool mIsWaiting{}; /**< the call it began in ended, and its coroutine goes on later */
        };

    private:
        // [Internal usage]
        LuaDebugger() = default;

        static auto OnBreak( lua_State *lua, lua_Debug *place ) -> void;

        /** Whether a step, or a wish to pause, ends at this line. */
        MKT_NODISCARD auto IsStepDone( lua_State *lua, core::i32 line ) const -> bool;
        auto Stop( lua_State *lua, LuaStopReason reason, const std::string &message ) -> void;
        auto StartStep( lua_State *lua, LuaResume kind ) -> void;
        auto EndStep() -> void;

        auto Place( std::vector<LuaBreakpoint> &breakpoints, const std::string &file, bool isSet ) -> void;

        /**
         * Breaks at every line of every script, for steps, or only at the breakpoints again. Luau's own single steps
         * begin only with the next call from outside, not in a function that runs already.
         */
        auto BreakEverywhere( bool isWanted ) -> void;
        static auto BreakAtEveryLine( lua_State *lua, bool isWanted ) -> void;
        auto TellChanged() const -> void;

        MKT_NODISCARD auto Find( lua_State *lua ) -> Machine *;
        MKT_NODISCARD auto FindFile( lua_State *lua, core::i32 level ) -> std::string;
        MKT_NODISCARD auto ReadFrames( lua_State *lua ) -> std::vector<LuaFrame>;

        /** Takes the value on top of the thread that stands still to where values are read. */
        auto TakeValue() -> void;

        // Each leaves the stack as it was. Indices are those of mWork.
        MKT_NODISCARD auto ReadValue( std::string name, int index ) -> LuaVariable;
        MKT_NODISCARD auto Describe( int index ) -> LuaDescription;
        MKT_NODISCARD auto HasChildren( int index ) -> bool;
        /** Runs @p code where an error, such as one of a getter, only ends it. It has a stack of its own, with the value of @p index. */
        auto Protect( int index, const std::function<void()> &code ) -> bool;

    private:
        LuaDebugHost mHost{};
        std::vector<std::function<void()>> mOnChanged{};
        std::vector<Machine> mMachines{};
        std::map<std::string, std::vector<LuaBreakpoint>> mBreakpoints{};
        std::vector<std::string> mWatchers{};
        bool mStopsAtErrors{ true };
        bool mIsReleased{};
        bool mIsPauseWanted{};
        bool mBreaksEverywhere{};

        std::optional<LuaStop> mStop{};
        lua_State *mThread{}; /**< that stands still */
        lua_State *mWork{};   /**< where values are read: a coroutine that failed can't run anything */
        core::u64 mStopCount{};
        std::optional<LuaResume> mResume{};
        std::vector<api::LuaReference> mValues{}; /**< what GetChildren reads; the number is the place and 1 */
        Step mStep{};
    };
}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_LUA_DEBUGGER_HH
