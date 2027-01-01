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

#include <cstdlib>
#include <cstring>
#include <new>
#include <string_view>

#include <ankerl/unordered_dense.h>

#include <fmt/format.h>

#include <Luau/CodeGen.h>
#include <Luau/Compiler.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Memory/HeapAllocator.hh>

#include <Scripting/Api/LuaScriptApi.hh>
#include <Scripting/Behaviour/LuaDebugger.hh>
#include <Scripting/Behaviour/LuaMachine.hh>

#include "LuaScriptApi.g.hh"

namespace mikoto::scripting {

    // Inlines and folds within a file.
    static constexpr int kOptimizationLevel{ 2 };

    // As fast as it gets while every line stays what it was.
    static constexpr int kDebugOptimizationLevel{ 1 };

    // Keeps the names of variables. Scripts take more memory for it, but run as fast.
    static constexpr int kDebugLevel{ 2 };

    // Room for one string and its error position.
    static constexpr int kErrorSlots{ 4 };

    static constexpr std::string_view kNativeComment{ "--!native" };

    // Starts the time limit with the outermost call.
    class LuaMachine::CallScope final {
    public:
        explicit CallScope( LuaMachine &machine ) : mMachine{ machine } {
            if ( mMachine.mDepth++ == 0 && mMachine.mLimit > 0 ) {
                mMachine.mStarted.store( GetTicks(), std::memory_order_relaxed );
            }
        }

        DISABLE_COPY_AND_MOVE_FOR( CallScope );

        ~CallScope() {
            if ( --mMachine.mDepth == 0 ) {
                mMachine.mStarted.store( 0, std::memory_order_relaxed );

                if ( mMachine.mDebugger ) {
                    mMachine.mDebugger->OnCallEnded( mMachine );
                }
            }
        }

    private:
        LuaMachine &mMachine;
    };

    static auto GetCompileOptions( const LuaDebugger *debugger = nullptr ) -> Luau::CompileOptions {
        Luau::CompileOptions options{};
        options.optimizationLevel = debugger && debugger->IsArmed() ? kDebugOptimizationLevel : kOptimizationLevel;
        options.debugLevel = debugger ? kDebugLevel : options.debugLevel;

        // Vector3( x, y, z ) compiles to an instruction, and native code knows the type by name.
        options.vectorCtor = "Vector3";
        options.vectorType = "Vector3";
        options.mutableGlobals = api::GetLuaMutableGlobals();
        return options;
    }

    // Numbers every member name of the API, so that an __index is a switch.
    static auto GetAtom( lua_State *, const char *text, size_t length ) -> int16_t {
        static const auto kAtoms{ [] {
            ankerl::unordered_dense::map<std::string_view, int16_t> atoms{};

            for ( const auto *name: api::kLuaAtomNames ) {
                atoms.emplace( name, static_cast<int16_t>( atoms.size() ) );
            }

            return atoms;
        }() };

        const auto found{ kAtoms.find( std::string_view{ text, length } ) };
        return found == kAtoms.end() ? int16_t{ -1 } : found->second;
    }

    // Luau takes pages for its small objects, so this runs rarely.
    static auto AllocateScriptMemory( void *, void *block, const size_t oldSize, const size_t newSize ) -> void * {
        if ( newSize == 0 ) {
            delete[] static_cast<core::ubyte *>( block );
            return nullptr;
        }

        const memory::AllocationScope memoryOwner{ "Scripts/Luau" };
        auto *memory{ new ( std::nothrow ) core::ubyte[newSize] };

        if ( memory && block ) {
            std::memcpy( memory, block, glm::min( oldSize, newSize ) );
            delete[] static_cast<core::ubyte *>( block );
        }

        return memory;
    }

    LuaMachine::LuaMachine( core::f32 timeLimit )
        : mState{ lua_newstate( AllocateScriptMemory, nullptr ) } {
        MKT_BEGIN_PROFILER();

        if ( !mState ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot create a Luau state." );
        }

        auto *callbacks{ lua_callbacks( mState ) };
        callbacks->userdata = this;
        callbacks->useratom = &GetAtom;

        luaL_openlibs( mState );
        mHasNative = Luau::CodeGen::isSupported();

        if ( mHasNative ) {
            Luau::CodeGen::create( mState );
        }

        if ( timeLimit > 0.0f ) {
            mLimit = std::chrono::duration_cast<Clock::duration>( std::chrono::duration<core::f32>{ timeLimit } ).count();
            mWatcher = std::thread{ [this] { Watch(); } };
        }
    }

    LuaMachine::~LuaMachine() {
        if ( mWatcher.joinable() ) {
            {
                const std::scoped_lock lock{ mWatchMutex };
                mStopWatching = true;
            }

            mWatchCondition.notify_all();
            mWatcher.join();
        }

        mConsole = {};
        lua_close( mState );
    }

    auto LuaMachine::Seal() -> void {
        luaL_sandbox( mState );

        // The one table scripts share on purpose.
        lua_getglobal( mState, "Shared" );
        lua_setreadonly( mState, -1, false );
        lua_pop( mState, 1 );
    }

    auto LuaMachine::SetOwner( void *owner ) -> void {
        mOwner = owner;
    }

    auto LuaMachine::GetState() const -> lua_State * {
        return mState;
    }

    auto LuaMachine::SetDebugger( LuaDebugger *debugger ) -> void {
        mDebugger = debugger;
    }

    auto LuaMachine::RestartTimeLimit() -> void {
        if ( mDepth > 0 && mLimit > 0 ) {
            mStarted.store( GetTicks(), std::memory_order_relaxed );
        }
    }

    auto LuaMachine::GetTicks() -> core::i64 {
        return Clock::now().time_since_epoch().count();
    }

    auto LuaMachine::Watch() -> void {
        auto *callbacks{ lua_callbacks( mState ) };
        std::unique_lock lock{ mWatchMutex };

        while ( !mWatchCondition.wait_for( lock, kWatchInterval, [this] { return mStopWatching; } ) ) {
            const auto started{ mStarted.load( std::memory_order_relaxed ) };

            // Luau allows this field, and only it, to be set from another thread.
            if ( started != 0 && GetTicks() - started > mLimit ) {
                callbacks->interrupt = &OnInterrupt;
            }
        }
    }

    // Runs inside the script, at a loop or a call.
    auto LuaMachine::OnInterrupt( lua_State *lua, int collecting ) -> void {
        // The collector asks too, where no error may be raised.
        if ( collecting >= 0 ) {
            return;
        }

        auto &machine{ *static_cast<LuaMachine *>( lua_callbacks( lua )->userdata ) };
        const auto now{ GetTicks() };
        const auto started{ machine.mStarted.load( std::memory_order_relaxed ) };
        lua_callbacks( lua )->interrupt = nullptr;

        // The call that was over the limit may have ended since.
        if ( started == 0 || now - started <= machine.mLimit ) {
            return;
        }

        // What catches the error ( another coroutine, pcall ) gets the full time again.
        machine.mStarted.store( now, std::memory_order_relaxed );
        lua_rawcheckstack( lua, kErrorSlots );

        // The script itself is the running function here, so the line is level 0's.
        luaL_where( lua, 0 );
        lua_pushfstring( lua, "stopped: it ran for over %g seconds without returning", std::chrono::duration<double>( Clock::duration{ machine.mLimit } ).count() );
        lua_concat( lua, 2 );
        lua_error( lua );
    }

    auto LuaMachine::TakeError( lua_State *lua ) -> std::string {
        size_t length{};
        const auto *text{ luaL_tolstring( lua, -1, &length ) };
        std::string error{ text, length };
        lua_pop( lua, 2 );
        return error;
    }

    auto LuaMachine::Load( const std::string &source, const std::string &name, std::string &error ) -> bool {
        const auto bytecode{ Luau::compile( source, GetCompileOptions() ) };

        if ( luau_load( mState, name.c_str(), bytecode.data(), bytecode.size(), 0 ) == 0 ) {
            return true;
        }

        error = TakeError( mState );
        return false;
    }

    auto LuaMachine::CompileNative( lua_State *thread, const std::string &source, LuaExecutionInfo &execution ) const -> void {
        MKT_BEGIN_PROFILER();
        execution.mWantsNative = source.find( kNativeComment ) != std::string::npos;

        if ( !execution.mWantsNative ) {
            return;
        }

        if ( !mHasNative ) {
            execution.mReason = "the processor is not supported";
            return;
        }

        const auto result{ Luau::CodeGen::compile( thread, -1, Luau::CodeGen::CodeGen_OnlyNativeModules ) };
        execution.mIsNative = result.result == Luau::CodeGen::CodeGenCompilationResult::Success;

        if ( !execution.mIsNative ) {
            execution.mReason = Luau::CodeGen::toString( result.result );
        }

        for ( const auto &failure: result.protoFailures ) {
            execution.mReason += fmt::format( "{}{} (line {}): {}", execution.mReason.empty() ? "" : "; ", failure.debugname.empty() ? "a function" : failure.debugname, failure.line,
                Luau::CodeGen::toString( failure.result ) );
        }
    }

    auto LuaMachine::ProtectedCall( lua_State *thread, const int arguments, const int results ) -> int {
        if ( !mDebugger || !mDebugger->IsArmed() ) {
            return lua_pcall( thread, arguments, results, 0 );
        }

        const auto handler{ lua_gettop( thread ) - arguments };
        lua_rawcheckstack( thread, 1 );
        lua_pushcfunction( thread, &LuaDebugger::OnError, "debugger" );
        lua_insert( thread, handler );
        const auto status{ lua_pcall( thread, arguments, results, handler ) };
        lua_remove( thread, handler );
        return status;
    }

    auto LuaMachine::RunOn( lua_State *thread, const std::string &source, const std::string &name, const std::string &file, int &results, LuaExecutionInfo &execution, std::string &error ) -> bool {
        const auto bytecode{ Luau::compile( source, GetCompileOptions( mDebugger ) ) };

        if ( luau_load( thread, name.c_str(), bytecode.data(), bytecode.size(), 0 ) != 0 ) {
            error = TakeError( thread );
            return false;
        }

        // Native code can't be followed line by line.
        if ( !mDebugger || !mDebugger->IsArmed() ) {
            CompileNative( thread, source, execution );
        }

        if ( mDebugger ) {
            mDebugger->OnLoaded( *this, thread, name, file );
        }

        const auto top{ lua_gettop( thread ) - 1 };
        const CallScope scope{ *this };

        if ( ProtectedCall( thread, 0, LUA_MULTRET ) != 0 ) {
            error = TakeError( thread );
            return false;
        }

        results = lua_gettop( thread ) - top;
        lua_rawcheckstack( mState, results );
        lua_xmove( thread, mState, results );
        return true;
    }

    auto LuaMachine::Run( const std::string &source, const std::string &name, const std::string &file, int &results, LuaExecutionInfo &execution, std::string &error ) -> bool {
        MKT_BEGIN_PROFILER();
        auto *thread{ lua_newthread( mState ) };
        luaL_sandboxthread( thread );
        const auto succeeded{ RunOn( thread, source, name, file, results, execution, error ) };

        // The thread sits below the results; the script's functions keep its globals alive.
        lua_remove( mState, succeeded ? -1 - results : -1 );
        return succeeded;
    }

    auto LuaMachine::Inspect( const std::string &source ) -> LuaExecutionInfo {
        LuaExecutionInfo execution{};
        std::string error{};

        if ( Load( source, "=inspect", error ) ) {
            CompileNative( mState, source, execution );
            lua_pop( mState, 1 );
        }

        return execution;
    }

    auto LuaMachine::RunConsole( const std::string &source, int &results, std::string &error ) -> bool {
        if ( !mConsole ) {
            luaL_sandboxthread( lua_newthread( mState ) );
            mConsole = api::LuaReference{ mState };
        }

        mConsole.Push( mState );
        auto *thread{ lua_tothread( mState, -1 ) };
        lua_pop( mState, 1 );

        LuaExecutionInfo execution{};
        return RunOn( thread, source, "=console", {}, results, execution, error );
    }

    auto LuaMachine::Call( int arguments, int results, std::string &error ) -> bool {
        const CallScope scope{ *this };

        if ( ProtectedCall( mState, arguments, results ) == 0 ) {
            return true;
        }

        error = TakeError( mState );
        return false;
    }

}// namespace mikoto::scripting
