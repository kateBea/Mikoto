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

#include <algorithm>
#include <cmath>
#include <filesystem>

#include <ankerl/unordered_dense.h>

#include <fmt/format.h>

#include <Luau/Compiler.h>

#include <Core/Profiler.hh>

#include <Scripting/Api/LuaScriptApi.hh>
#include <Scripting/Behaviour/LuaDebugger.hh>
#include <Scripting/Behaviour/LuaMachine.hh>

namespace mikoto::scripting {

    using api::LuaReference;
    using api::LuaStackScope;

    static constexpr core::usize kMostFrames{ 100 };
    static constexpr core::usize kMostChildren{ 500 };
    static constexpr core::usize kLongestText{ 200 };
    static constexpr core::cstr kProtectedName{ "debugger" };

    // ---------------------------------------------------------------- What objects of the engine have

    // Members that can be read, by type. Objects can't be gone through, but the definitions for code editors name them:
    //
    //     declare extern type Transform extends Component with
    //         Position: Vector3
    //         function Rotate( self, angles: Vector3 ): ()
    //     end
    using TypeMembers = ankerl::unordered_dense::map<std::string, std::vector<std::string>>;

    static auto ReadTypeMembers( std::string_view text ) -> TypeMembers {
        static constexpr std::string_view kStart{ "declare extern type " };
        static constexpr std::string_view kBase{ " extends " };
        static constexpr std::string_view kWith{ " with" };

        TypeMembers members{};
        std::vector<std::string> *current{};

        while ( !text.empty() ) {
            auto line{ text.substr( 0, text.find( '\n' ) ) };
            text.remove_prefix( std::min( line.size() + 1, text.size() ) );

            if ( line.starts_with( kStart ) ) {
                line.remove_prefix( kStart.size() );
                line = line.substr( 0, line.rfind( kWith ) );
                const auto base{ line.find( kBase ) };
                const std::string name{ line.substr( 0, base ) };
                std::vector<std::string> inherited{};

                if ( base != std::string_view::npos ) {
                    if ( const auto found{ members.find( std::string{ line.substr( base + kBase.size() ) } ) }; found != members.end() ) {
                        inherited = found->second;
                    }
                }

                current = &( members[name] = std::move( inherited ) );
                continue;
            }

            if ( line.starts_with( "end" ) ) {
                current = nullptr;
            }

            const auto start{ line.find_first_not_of( ' ' ) };
            const auto colon{ line.find( ':' ) };

            if ( !current || start == std::string_view::npos || colon == std::string_view::npos || line.substr( start ).starts_with( "--" ) || line.substr( start ).starts_with( "function " ) ) {
                continue;
            }

            // What is written as a value but is called.
            const auto name{ line.substr( start, colon - start ) };
            const auto type{ line.substr( std::min( colon + 2, line.size() ) ) };

            if ( !type.starts_with( "(" ) && std::find( current->begin(), current->end(), name ) == current->end() ) {
                current->emplace_back( name );
            }
        }

        return members;
    }

    static auto GetTypeMembers( const std::string &type ) -> const std::vector<std::string> * {
        static const auto kMembers{ ReadTypeMembers( api::GetLuaTypeDefinitions() ) };
        const auto found{ kMembers.find( type ) };
        return found != kMembers.end() && !found->second.empty() ? &found->second : nullptr;
    }

    // ---------------------------------------------------------------- The host and the breakpoints

    auto LuaDebugger::Get() -> LuaDebugger & {
        static LuaDebugger debugger{};
        return debugger;
    }

    auto LuaDebugger::SetHost( LuaDebugHost host ) -> void {
        mHost = std::move( host );
    }

    auto LuaDebugger::AddOnChanged( std::function<void()> listener ) -> void {
        mOnChanged.push_back( std::move( listener ) );
    }

    auto LuaDebugger::TellChanged() const -> void {
        for ( const auto &listener: mOnChanged ) {
            listener();
        }
    }

    // Takes breakpoints in or out of every loaded copy of the file. Luau puts them at the next line that has code.
    auto LuaDebugger::Place( std::vector<LuaBreakpoint> &breakpoints, const std::string &file, const bool isSet ) -> void {
        for ( const auto &machine: mMachines ) {
            auto *lua{ machine.mMachine->GetState() };

            for ( const auto &script: machine.mScripts ) {
                if ( script.mFile != file ) {
                    continue;
                }

                const LuaStackScope scope{ lua };
                lua_rawcheckstack( lua, 1 );
                script.mFunction.Push( lua );

                for ( auto &breakpoint: breakpoints ) {
                    const auto place{ lua_breakpoint( lua, -1, breakpoint.mLine, isSet ) };
                    breakpoint.mPlace = place > 0 ? place : breakpoint.mPlace;
                }
            }
        }
    }

    auto LuaDebugger::NormalizeFile( const std::string_view file ) -> std::string {
        const auto text{ std::filesystem::u8path( file.begin(), file.end() ).lexically_normal().generic_u8string() };
        std::string normalized{ text.begin(), text.end() };

        if ( normalized.size() > 1 && normalized[1] == ':' && normalized[0] >= 'a' && normalized[0] <= 'z' ) {
            normalized[0] = static_cast<char>( normalized[0] - 'a' + 'A' );
        }

        return normalized;
    }

    auto LuaDebugger::SetBreakpoints( const std::string &path, const std::vector<core::i32> &lines ) -> void {
        const auto file{ NormalizeFile( path ) };
        auto &breakpoints{ mBreakpoints[file] };
        Place( breakpoints, file, false );
        breakpoints.clear();

        for ( const auto line: lines ) {
            breakpoints.push_back( { .mLine = line } );
        }

        std::sort( breakpoints.begin(), breakpoints.end(), []( const LuaBreakpoint &left, const LuaBreakpoint &right ) { return left.mLine < right.mLine; } );
        breakpoints.erase( std::unique( breakpoints.begin(), breakpoints.end(), []( const LuaBreakpoint &left, const LuaBreakpoint &right ) { return left.mLine == right.mLine; } ), breakpoints.end() );
        Place( breakpoints, file, true );

        if ( breakpoints.empty() ) {
            mBreakpoints.erase( file );
        }

        TellChanged();
    }

    auto LuaDebugger::ToggleBreakpoint( const std::string &file, const core::i32 line ) -> void {
        std::vector<core::i32> lines{};
        bool isNew{ true };

        for ( const auto &breakpoint: GetBreakpoints( file ) ) {
            if ( breakpoint.mLine == line ) {
                isNew = false;
            }
            else {
                lines.push_back( breakpoint.mLine );
            }
        }

        if ( isNew ) {
            lines.push_back( line );
        }

        SetBreakpoints( file, lines );
    }

    auto LuaDebugger::ClearBreakpoints() -> void {
        for ( auto &[file, breakpoints]: mBreakpoints ) {
            Place( breakpoints, file, false );
        }

        mBreakpoints.clear();
        TellChanged();
    }

    auto LuaDebugger::GetBreakpoints( const std::string &file ) const -> const std::vector<LuaBreakpoint> & {
        static const std::vector<LuaBreakpoint> kNone{};
        const auto found{ mBreakpoints.find( NormalizeFile( file ) ) };
        return found != mBreakpoints.end() ? found->second : kNone;
    }

    auto LuaDebugger::GetBreakpoints() const -> const std::map<std::string, std::vector<LuaBreakpoint>> & {
        return mBreakpoints;
    }

    auto LuaDebugger::SetStopsAtErrors( const bool isWanted ) -> void {
        mStopsAtErrors = isWanted;
    }

    auto LuaDebugger::StopsAtErrors() const -> bool {
        return mStopsAtErrors;
    }

    auto LuaDebugger::SetWatched( const std::string_view who, const bool isWatched ) -> void {
        const auto found{ std::find( mWatchers.begin(), mWatchers.end(), who ) };

        if ( isWatched && found == mWatchers.end() ) {
            mWatchers.emplace_back( who );
        }
        else if ( !isWatched && found != mWatchers.end() ) {
            mWatchers.erase( found );
        }
    }

    auto LuaDebugger::IsArmed() const -> bool {
        return mHost.mWait && ( !mBreakpoints.empty() || !mWatchers.empty() );
    }

    // ---------------------------------------------------------------- Machines

    auto LuaDebugger::Attach( LuaMachine &machine, std::function<LuaDescription( lua_State *lua, int index )> describe ) -> void {
        mMachines.push_back( { .mMachine = &machine, .mDescribe = std::move( describe ) } );
        lua_callbacks( machine.GetState() )->debugbreak = &OnBreak;
    }

    auto LuaDebugger::Detach( const LuaMachine &machine ) -> void {
        // Its references end before the machine does.
        if ( mStep.mThread && Find( mStep.mThread ) && Find( mStep.mThread )->mMachine == &machine ) {
            mStep = {};
        }

        std::erase_if( mMachines, [&machine]( const Machine &attached ) { return attached.mMachine == &machine; } );
    }

    auto LuaDebugger::Find( lua_State *lua ) -> Machine * {
        const auto *owner{ static_cast<const LuaMachine *>( lua_callbacks( lua )->userdata ) };
        const auto found{ std::find_if( mMachines.begin(), mMachines.end(), [owner]( const Machine &machine ) { return machine.mMachine == owner; } ) };
        return found != mMachines.end() ? &*found : nullptr;
    }

    auto LuaDebugger::OnLoaded( LuaMachine &machine, lua_State *lua, const std::string &chunk, const std::string &path ) -> void {
        auto *attached{ Find( machine.GetState() ) };

        if ( !attached || path.empty() ) {
            return;
        }

        const auto file{ NormalizeFile( path ) };

        // A file that is loaded again is another script. Functions of the old one may still run, so both stay.
        lua_pushvalue( lua, -1 );
        attached->mScripts.push_back( { .mChunk = chunk, .mFile = file, .mFunction = LuaReference{ lua } } );

        if ( const auto found{ mBreakpoints.find( file ) }; found != mBreakpoints.end() ) {
            Place( found->second, file, true );
        }

        if ( mBreaksEverywhere ) {
            BreakAtEveryLine( lua, true );
        }
    }

    auto LuaDebugger::FindFile( lua_State *lua, const core::i32 level ) -> std::string {
        const auto *machine{ Find( lua ) };
        lua_Debug function{};

        if ( !machine || !lua_getinfo( lua, level, "s", &function ) ) {
            return {};
        }

        // The latest of that name: LuaBehaviourRuntime gives every file another one.
        const auto found{ std::find_if( machine->mScripts.rbegin(), machine->mScripts.rend(), [&function]( const Script &script ) { return script.mChunk == function.source; } ) };
        return found != machine->mScripts.rend() ? found->mFile : std::string{};
    }

    // ---------------------------------------------------------------- Step by step

    // The function on top of the stack, with all functions in it.
    auto LuaDebugger::BreakAtEveryLine( lua_State *lua, const bool isWanted ) -> void {
        // Luau answers with the next line that has code, or with -1 after the last one.
        for ( auto line{ lua_breakpoint( lua, -1, 1, isWanted ) }; line > 0; line = lua_breakpoint( lua, -1, line + 1, isWanted ) ) {
        }
    }

    auto LuaDebugger::BreakEverywhere( const bool isWanted ) -> void {
        if ( mBreaksEverywhere == isWanted ) {
            return;
        }

        MKT_BEGIN_PROFILER();
        mBreaksEverywhere = isWanted;

        for ( const auto &machine: mMachines ) {
            auto *lua{ machine.mMachine->GetState() };
            const LuaStackScope scope{ lua };
            lua_rawcheckstack( lua, 1 );

            for ( const auto &script: machine.mScripts ) {
                script.mFunction.Push( lua );
                BreakAtEveryLine( lua, isWanted );
                lua_pop( lua, 1 );
            }
        }

        if ( !isWanted ) {
            for ( auto &[file, breakpoints]: mBreakpoints ) {
                Place( breakpoints, file, true );
            }
        }
    }

    auto LuaDebugger::StartStep( lua_State *lua, const LuaResume kind ) -> void {
        lua_Debug place{};
        ( void )lua_getinfo( lua, 0, "l", &place );
        lua_rawcheckstack( lua, 1 );
        lua_pushthread( lua );
        mStep = {
            .mKind = kind,
            .mThread = lua,
            .mKeepsThread = LuaReference{ lua },
            .mDepth = lua_stackdepth( lua ),
            .mLine = place.currentline,
        };
        BreakEverywhere( true );
    }

    auto LuaDebugger::EndStep() -> void {
        mStep = {};
        mIsPauseWanted = false;
        BreakEverywhere( false );
    }

    auto LuaDebugger::IsStepDone( lua_State *lua, const core::i32 line ) const -> bool {
        if ( mIsPauseWanted ) {
            return true;
        }

        if ( !mStep.mThread ) {
            return false;
        }

        if ( lua != mStep.mThread ) {
            // Into a coroutine, or back from one that waits or ended. One that the step only passes is run by the
            // step's own thread, which is neither.
            return !mStep.mIsWaiting && ( mStep.mKind == LuaResume::eStepInto || lua_costatus( lua, mStep.mThread ) != LUA_CONOR );
        }

        const auto depth{ lua_stackdepth( lua ) };

        switch ( mStep.mKind ) {
            case LuaResume::eStepInto:
                return depth != mStep.mDepth || line != mStep.mLine;
            case LuaResume::eStepOver:
                return depth < mStep.mDepth || ( depth == mStep.mDepth && line != mStep.mLine );
            default:
                return depth < mStep.mDepth;
        }
    }

    auto LuaDebugger::OnCallEnded( LuaMachine &machine ) -> void {
        if ( !mStep.mThread || mStop || Find( mStep.mThread ) != Find( machine.GetState() ) ) {
            return;
        }

        // A coroutine that waits goes on in a later frame, and the step with it.
        if ( mStep.mThread != machine.GetState() && lua_status( mStep.mThread ) == LUA_YIELD ) {
            mStep.mIsWaiting = true;
            return;
        }

        EndStep();
    }

    auto LuaDebugger::Pause() -> void {
        if ( !mStop ) {
            mIsPauseWanted = true;
            BreakEverywhere( true );
        }
    }

    // ---------------------------------------------------------------- Standing still

    auto LuaDebugger::OnBreak( lua_State *lua, lua_Debug *place ) -> void {
        auto &debugger{ Get() };

        // Reading a variable may run functions of scripts.
        if ( debugger.mStop ) {
            return;
        }

        const auto &breakpoints{ debugger.GetBreakpoints( debugger.FindFile( lua, 0 ) ) };
        const bool isBreakpoint{ std::any_of( breakpoints.begin(), breakpoints.end(), [place]( const LuaBreakpoint &breakpoint ) { return breakpoint.mPlace == place->currentline; } ) };

        if ( isBreakpoint ) {
            debugger.Stop( lua, LuaStopReason::eBreakpoint, {} );
        }
        else if ( debugger.IsStepDone( lua, place->currentline ) ) {
            debugger.Stop( lua, debugger.mIsPauseWanted ? LuaStopReason::ePause : LuaStopReason::eStep, {} );
        }
    }

    auto LuaDebugger::OnError( lua_State *lua ) -> int {
        auto &debugger{ Get() };

        if ( debugger.mStopsAtErrors && !debugger.mWatchers.empty() ) {
            size_t length{};
            const auto *text{ luaL_tolstring( lua, 1, &length ) };
            const std::string message{ text, length };
            lua_pop( lua, 1 );
            debugger.Stop( lua, LuaStopReason::eError, message );
        }

        lua_settop( lua, 1 );
        return 1;
    }

    auto LuaDebugger::OnCoroutineError( lua_State *coroutine, const std::string &message ) -> void {
        if ( mStopsAtErrors && !mWatchers.empty() ) {
            Stop( coroutine, LuaStopReason::eError, message );
        }
    }

    auto LuaDebugger::ReadFrames( lua_State *lua ) -> std::vector<LuaFrame> {
        std::vector<LuaFrame> frames{};
        lua_Debug function{};

        for ( core::i32 level{}; frames.size() < kMostFrames && lua_getinfo( lua, level, "sln", &function ); ++level ) {
            auto file{ FindFile( lua, level ) };

            // Functions in C and the engine's own say nothing to somebody who looks for a mistake in a script.
            if ( file.empty() ) {
                continue;
            }

            const std::string name{ function.name ? function.name : "" };
            frames.push_back( {
                .mFunction = name,
                .mFile = std::move( file ),
                .mLine = function.currentline,
                .mLevel = level,
            } );
        }

        return frames;
    }

    auto LuaDebugger::Stop( lua_State *lua, const LuaStopReason reason, const std::string &message ) -> void {
        if ( mStop || mIsReleased || !mHost.mWait || ( mHost.mCanStop && !mHost.mCanStop() ) ) {
            return;
        }

        auto *machine{ Find( lua ) };
        auto frames{ machine ? ReadFrames( lua ) : std::vector<LuaFrame>{} };

        if ( frames.empty() ) {
            return;
        }

        MKT_BEGIN_PROFILER();
        mStep = {};
        mIsPauseWanted = false;
        mThread = lua;
        mWork = lua_status( lua ) == LUA_OK ? lua : lua_mainthread( lua );
        mStop = LuaStop{ .mReason = reason, .mMessage = message, .mFrames = std::move( frames ) };
        mResume.reset();
        ++mStopCount;

        // The name of whatever "self" is says whose script it is.
        for ( const auto &variable: GetVariables( 0 ) ) {
            if ( variable.mName == "self" ) {
                mStop->mWhere = variable.mValue;
            }
        }

        mHost.mWait( [this] { return mResume.has_value(); } );
        const auto how{ mResume.value_or( LuaResume::eContinue ) };
        mValues.clear();
        mStop.reset();
        mThread = nullptr;
        mWork = nullptr;
        mResume.reset();

        // The time that somebody looked isn't the script's.
        if ( auto *again{ Find( lua ) } ) {
            again->mMachine->RestartTimeLimit();
        }

        // Nothing follows an error: the call ends.
        if ( how != LuaResume::eContinue && reason != LuaStopReason::eError ) {
            StartStep( lua, how );
        }
        else {
            EndStep();
        }
    }

    auto LuaDebugger::IsStopped() const -> bool {
        return GetStop() != nullptr;
    }

    auto LuaDebugger::GetStop() const -> const LuaStop * {
        return mStop && !mResume ? &*mStop : nullptr;
    }

    auto LuaDebugger::GetStopCount() const -> core::u64 {
        return mStopCount;
    }

    auto LuaDebugger::Resume( const LuaResume how ) -> void {
        if ( mStop ) {
            mResume = how;
        }
    }

    auto LuaDebugger::Release() -> void {
        mIsReleased = true;

        if ( mStop ) {
            Resume( LuaResume::eContinue );
        }
        else {
            EndStep();
        }
    }

    auto LuaDebugger::Arm() -> void {
        mIsReleased = false;
    }

    // ---------------------------------------------------------------- Variables

    auto LuaDebugger::TakeValue() -> void {
        if ( mThread != mWork ) {
            lua_xmove( mThread, mWork, 1 );
        }
    }

    auto LuaDebugger::Protect( const int index, const std::function<void()> &code ) -> bool {
        const auto top{ lua_gettop( mWork ) };
        const auto value{ lua_absindex( mWork, index ) };
        lua_rawcheckstack( mWork, LUA_MINSTACK );
        lua_pushlightuserdata( mWork, const_cast<std::function<void()> *>( &code ) );
        lua_pushcclosure( mWork, []( lua_State *lua ) -> int {
            ( *static_cast<const std::function<void()> *>( lua_tolightuserdata( lua, lua_upvalueindex( 1 ) ) ) )();
            return 0;
        }, kProtectedName, 1 );
        lua_pushvalue( mWork, value );

        const bool isFine{ lua_pcall( mWork, 1, 0, 0 ) == 0 };
        lua_settop( mWork, top );
        return isFine;
    }

    auto LuaDebugger::Describe( const int index ) -> LuaDescription {
        const auto *machine{ Find( mWork ) };
        return machine && machine->mDescribe ? machine->mDescribe( mWork, index ) : LuaDescription{};
    }

    auto LuaDebugger::HasChildren( const int index ) -> bool {
        if ( lua_istable( mWork, index ) ) {
            const LuaStackScope scope{ mWork };
            return lua_rawiter( mWork, index, 0 ) >= 0;
        }

        return lua_isuserdata( mWork, index ) && GetTypeMembers( luaL_typename( mWork, index ) ) != nullptr;
    }

    static auto Shorten( std::string text ) -> std::string {
        if ( text.size() <= kLongestText ) {
            return text;
        }

        // Not in the middle of a letter.
        auto end{ kLongestText };

        while ( end > 0 && ( text[end] & 0xC0 ) == 0x80 ) {
            --end;
        }

        return text.substr( 0, end ) + "...";
    }

    static auto CountEntries( lua_State *lua, const int table ) -> core::usize {
        core::usize count{};
        int iterator{};

        while ( ( iterator = lua_rawiter( lua, table, iterator ) ) >= 0 ) {
            lua_pop( lua, 2 );
            ++count;
        }

        return count;
    }

    auto LuaDebugger::ReadValue( std::string name, const int index ) -> LuaVariable {
        auto *lua{ mWork };
        const LuaStackScope scope{ lua };
        lua_rawcheckstack( lua, LUA_MINSTACK );
        lua_pushvalue( lua, index );
        const auto value{ lua_gettop( lua ) };
        LuaVariable variable{ .mName = std::move( name ), .mType = luaL_typename( lua, value ) };

        switch ( lua_type( lua, value ) ) {
            case LUA_TVECTOR: {
                const auto *vector{ lua_tovector( lua, value ) };
                variable.mValue = fmt::format( "({:.6g}, {:.6g}, {:.6g})", vector[0], vector[1], vector[2] );
                variable.mType = "Vector3";
                return variable;
            }
            case LUA_TSTRING: {
                size_t length{};
                const auto *text{ lua_tolstring( lua, value, &length ) };
                variable.mValue = '"' + Shorten( { text, length } ) + '"';
                return variable;
            }
            case LUA_TTABLE: {
                const auto description{ Describe( value ) };
                const auto count{ CountEntries( lua, value ) };
                variable.mValue = !description.mText.empty() ? description.mText : count == 0 ? "{}" : fmt::format( "{{ {} }}", count );
                break;
            }
            case LUA_TTHREAD:
                variable.mType = "coroutine";
                variable.mValue = lua_costatus( lua, lua_tothread( lua, value ) ) == LUA_COFIN ? "ended" : "waiting";
                return variable;
            case LUA_TFUNCTION: {
                lua_Debug function{};
                lua_pushvalue( lua, value );
                ( void )lua_getinfo( lua, -1, "sn", &function );
                lua_pop( lua, 1 );
                variable.mValue = function.linedefined > 0 ? fmt::format( "{}, line {}", function.name ? function.name : "function", function.linedefined ) : function.name ? function.name : "function";
                return variable;
            }
            default: {
                // tostring may be a function of a script or of the engine.
                if ( !Protect( value, [&] {
                         size_t length{};
                         const auto *text{ luaL_tolstring( lua, 1, &length ) };
                         variable.mValue = Shorten( { text, length } );
                     } ) ) {
                    variable.mValue = variable.mType;
                }

                break;
            }
        }

        if ( HasChildren( value ) ) {
            lua_pushvalue( lua, value );
            mValues.push_back( LuaReference{ lua } );
            variable.mChildren = static_cast<core::u32>( mValues.size() );
        }

        return variable;
    }

    // A variable that hides another one of its name takes its place.
    static auto AddVariable( std::vector<LuaVariable> &variables, LuaVariable variable ) -> void {
        const auto same{ std::find_if( variables.begin(), variables.end(), [&variable]( const LuaVariable &other ) { return other.mName == variable.mName; } ) };

        if ( same != variables.end() ) {
            *same = std::move( variable );
        }
        else {
            variables.push_back( std::move( variable ) );
        }
    }

    auto LuaDebugger::GetVariables( const core::usize frame ) -> std::vector<LuaVariable> {
        std::vector<LuaVariable> variables{};

        if ( !mStop || frame >= mStop->mFrames.size() ) {
            return variables;
        }

        const LuaStackScope scope{ mThread };
        const LuaStackScope work{ mWork };
        const auto level{ mStop->mFrames[frame].mLevel };
        lua_rawcheckstack( mThread, LUA_MINSTACK );
        lua_rawcheckstack( mWork, LUA_MINSTACK );

        for ( int index{ 1 };; ++index ) {
            const auto *name{ lua_getlocal( mThread, level, index ) };

            if ( !name ) {
                break;
            }

            TakeValue();

            // Such as "(for index)".
            if ( *name != '(' && *name != '\0' ) {
                AddVariable( variables, ReadValue( name, -1 ) );
            }

            lua_pop( mWork, 1 );
        }

        lua_Debug function{};

        if ( !lua_getinfo( mThread, level, "f", &function ) ) {
            return variables;
        }

        TakeValue();
        const auto locals{ variables.size() };

        for ( int index{ 1 };; ++index ) {
            const auto *name{ lua_getupvalue( mWork, -1, index ) };

            if ( !name ) {
                break;
            }

            const bool isHidden{ std::any_of( variables.begin(), variables.begin() + static_cast<std::ptrdiff_t>( locals ), [name]( const LuaVariable &local ) { return local.mName == name; } ) };

            if ( *name != '\0' && !isHidden ) {
                variables.push_back( ReadValue( name, -1 ) );
            }

            lua_pop( mWork, 1 );
        }

        return variables;
    }

    auto LuaDebugger::GetChildren( const core::u32 reference ) -> std::vector<LuaVariable> {
        std::vector<LuaVariable> children{};

        if ( !mStop || reference == 0 || reference > mValues.size() ) {
            return children;
        }

        auto *lua{ mWork };
        const LuaStackScope scope{ lua };
        lua_rawcheckstack( lua, LUA_MINSTACK );
        mValues[reference - 1].Push( lua );
        const auto value{ lua_gettop( lua ) };

        const auto readMember{ [&]( const std::string &name ) {
            // A getter of the engine, which may have nothing to say, such as a transform of a destroyed actor.
            ( void )Protect( value, [&] {
                if ( lua_getfield( lua, 1, name.c_str() ) != LUA_TFUNCTION ) {
                    children.push_back( ReadValue( name, -1 ) );
                }
            } );
        } };

        if ( !lua_istable( lua, value ) ) {
            if ( const auto *members{ GetTypeMembers( luaL_typename( lua, value ) ) } ) {
                for ( const auto &member: *members ) {
                    readMember( member );
                }
            }

            return children;
        }

        const auto description{ Describe( value ) };

        // Lists come in their order, everything else by name.
        struct Entry {
            double mNumber{ HUGE_VAL };
            LuaVariable mVariable{};
        };

        std::vector<Entry> entries{};
        int iterator{};

        while ( entries.size() < kMostChildren && ( iterator = lua_rawiter( lua, value, iterator ) ) >= 0 ) {
            Entry entry{};
            std::string name{};

            if ( lua_type( lua, -2 ) == LUA_TNUMBER ) {
                entry.mNumber = lua_tonumber( lua, -2 );
                name = fmt::format( "[{}]", entry.mNumber );
            }
            else if ( lua_type( lua, -2 ) == LUA_TSTRING ) {
                name = lua_tostring( lua, -2 );
            }
            else {
                name = fmt::format( "[{}]", ReadValue( {}, -2 ).mValue );
            }

            if ( description.mHidden.empty() || name != description.mHidden ) {
                entry.mVariable = ReadValue( std::move( name ), -1 );
                entries.push_back( std::move( entry ) );
            }

            lua_pop( lua, 2 );
        }

        std::sort( entries.begin(), entries.end(), []( const Entry &left, const Entry &right ) {
            return left.mNumber != right.mNumber ? left.mNumber < right.mNumber : left.mVariable.mName < right.mVariable.mName;
        } );

        for ( auto &entry: entries ) {
            children.push_back( std::move( entry.mVariable ) );
        }

        for ( const auto &member: description.mMembers ) {
            readMember( member );
        }

        return children;
    }

    auto LuaDebugger::Evaluate( const core::usize frame, const std::string &expression ) -> LuaVariable {
        LuaVariable result{ .mName = expression };

        if ( !mStop || frame >= mStop->mFrames.size() ) {
            return result;
        }

        auto *lua{ mWork };
        const LuaStackScope scope{ mThread };
        const LuaStackScope work{ lua };
        const auto level{ mStop->mFrames[frame].mLevel };
        lua_rawcheckstack( mThread, LUA_MINSTACK );
        lua_rawcheckstack( lua, LUA_MINSTACK );

        // Globals of its own, which fall back to those of the function: its variables. They are copies, so an
        // expression reads them but can't set them.
        lua_Debug function{};

        if ( !lua_getinfo( mThread, level, "f", &function ) ) {
            return result;
        }

        TakeValue();
        const auto running{ lua_gettop( lua ) };
        lua_newtable( lua );
        const auto environment{ lua_gettop( lua ) };
        lua_newtable( lua );
        lua_getfenv( lua, running );
        lua_setfield( lua, -2, "__index" );
        lua_setmetatable( lua, environment );

        for ( int index{ 1 };; ++index ) {
            const auto *name{ lua_getupvalue( lua, running, index ) };

            if ( !name ) {
                break;
            }

            lua_rawsetfield( lua, environment, name );
        }

        for ( int index{ 1 };; ++index ) {
            const auto *name{ lua_getlocal( mThread, level, index ) };

            if ( !name ) {
                break;
            }

            TakeValue();
            lua_rawsetfield( lua, environment, name );
        }

        const auto bytecode{ Luau::compile( "return " + expression ) };

        if ( luau_load( lua, "=expression", bytecode.data(), bytecode.size(), environment ) != 0 || lua_pcall( lua, 0, 1, 0 ) != 0 ) {
            size_t length{};
            const auto *text{ luaL_tolstring( lua, -1, &length ) };
            result.mValue = { text, length };
            return result;
        }

        return ReadValue( expression, -1 );
    }
}// namespace mikoto::scripting
