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
#include <array>
#include <charconv>
#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <thread>

#if MIKOTO_MODULE_NETWORKING
#include <asio.hpp>
#endif

#include <Scripting/Behaviour/LuaDebugger.hh>

#include <Application/DebugAdapter.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using scripting::LuaDebugger;
    using scripting::LuaResume;
    using scripting::LuaStopReason;

    static constexpr cstr kName{ "debug adapter" };
    static constexpr u32 kThread{ 1 }; // there is only one
    // Variables of a frame have numbers from here on; below are those of tables and objects.
    static constexpr u32 kFirstFrame{ 1u << 24 };

    // ---------------------------------------------------------------- The port

#if MIKOTO_MODULE_NETWORKING
    /** One client at a time. Its thread only moves bytes: the editor takes the messages when it has time. */
    class DebugAdapter::Connection final {
    public:
        explicit Connection( const u16 port )
            : mAcceptor{ mContext, { asio::ip::address_v4::loopback(), port } } {
            Accept();
            mThread = std::thread{ [this] { mContext.run(); } };
        }

        auto TakeMessages() -> std::deque<std::string> {
            const std::scoped_lock lock{ mMutex };
            return std::exchange( mMessages, {} );
        }

        auto Send( std::string message ) -> void {
            asio::post( mContext, [this, message = std::move( message )]() mutable {
                mOutgoing.push_back( std::move( message ) );

                if ( mOutgoing.size() == 1 ) {
                    Write();
                }
            } );
        }

        auto IsConnected() -> bool {
            const std::scoped_lock lock{ mMutex };
            return mIsConnected;
        }

        ~Connection() {
            mContext.stop();
            mThread.join();
        }

    private:
        auto Accept() -> void {
            mAcceptor.async_accept( [this]( const asio::error_code &error, asio::ip::tcp::socket socket ) {
                if ( error ) {
                    return;
                }

                // A second client would only confuse the first one.
                if ( mSocket && mSocket->is_open() ) {
                    asio::error_code ignored{};
                    ( void )socket.close( ignored );
                }
                else {
                    mSocket = std::make_unique<asio::ip::tcp::socket>( std::move( socket ) );
                    mIncoming.clear();
                    mOutgoing.clear();
                    SetConnected( true );
                    Read();
                }

                Accept();
            } );
        }

        auto SetConnected( const bool isConnected ) -> void {
            const std::scoped_lock lock{ mMutex };
            mIsConnected = isConnected;
        }

        auto Close() -> void {
            asio::error_code ignored{};
            ( void )mSocket->close( ignored );
            SetConnected( false );
        }

        auto Read() -> void {
            mSocket->async_read_some( asio::buffer( mBlock ), [this]( const asio::error_code &error, const usize size ) {
                if ( error ) {
                    Close();
                    return;
                }

                mIncoming.append( mBlock.data(), size );

                if ( TakeWhole() ) {
                    Read();
                }
                else {
                    Close();
                }
            } );
        }

        // "Content-Length: 119", an empty line, and that many bytes. False for something that isn't the protocol.
        auto TakeWhole() -> bool {
            static constexpr std::string_view kLength{ "Content-Length: " };
            static constexpr std::string_view kHeaderEnd{ "\r\n\r\n" };
            static constexpr usize kLongestHeader{ 1024 };
            static constexpr usize kLongestMessage{ 16 * 1024 * 1024 };

            while ( true ) {
                const auto end{ mIncoming.find( kHeaderEnd ) };

                if ( end == std::string::npos ) {
                    return mIncoming.size() <= kLongestHeader;
                }

                const auto place{ mIncoming.find( kLength ) };
                usize length{};

                if ( place > end || std::from_chars( mIncoming.data() + place + kLength.size(), mIncoming.data() + end, length ).ec != std::errc{} || length > kLongestMessage ) {
                    return false;
                }

                const auto start{ end + kHeaderEnd.size() };

                if ( mIncoming.size() < start + length ) {
                    return true;
                }

                const std::scoped_lock lock{ mMutex };
                mMessages.push_back( mIncoming.substr( start, length ) );
                mIncoming.erase( 0, start + length );
            }
        }

        auto Write() -> void {
            if ( !mSocket || !mSocket->is_open() ) {
                mOutgoing.clear();
                return;
            }

            asio::async_write( *mSocket, asio::buffer( mOutgoing.front() ), [this]( const asio::error_code &error, usize ) {
                if ( error ) {
                    mOutgoing.clear();
                    return;
                }

                // The connection may be another one by now, with nothing to send.
                if ( !mOutgoing.empty() ) {
                    mOutgoing.pop_front();
                }

                if ( !mOutgoing.empty() ) {
                    Write();
                }
            } );
        }

    private:
        asio::io_context mContext{};
        asio::ip::tcp::acceptor mAcceptor;
        std::unique_ptr<asio::ip::tcp::socket> mSocket{};
        std::array<char, 4096> mBlock{};
        std::string mIncoming{};
        std::deque<std::string> mOutgoing{};
        std::thread mThread{};

        std::mutex mMutex{};
        std::deque<std::string> mMessages{};
        bool mIsConnected{};
    };
#else
    class DebugAdapter::Connection final {
    public:
        explicit Connection( u16 ) {
            throw std::runtime_error{ "The editor was built without its Networking module." };
        }

        auto TakeMessages() -> std::deque<std::string> { return {}; }
        auto Send( const std::string & ) -> void {}
        auto IsConnected() -> bool { return false; }
    };
#endif

    DebugAdapter::DebugAdapter( LuaDebugger &debugger )
        : mDebugger{ debugger } {
    }

    DebugAdapter::~DebugAdapter() = default;

    auto DebugAdapter::SetPort( const u16 port ) -> void {
        if ( port == mPort ) {
            return;
        }

        Forget();
        mConnection.reset();
        mProblem.clear();
        mPort = port;

        if ( port == 0 ) {
            return;
        }

        try {
            mConnection = eastl::make_unique<Connection>( port );
        } catch ( const std::exception &error ) {
            mProblem = error.what();
        }
    }

    auto DebugAdapter::IsConnected() const -> bool {
        return mConnection && mConnection->IsConnected();
    }

    auto DebugAdapter::GetProblem() const -> const std::string & {
        return mProblem;
    }

    // ---------------------------------------------------------------- Messages

    auto DebugAdapter::Forget() -> void {
        if ( !mIsInitialized ) {
            return;
        }

        // Nobody is there any more who could let it go on.
        mIsInitialized = false;
        mWasStopped = false;
        mBreakpoints.clear();
        mDebugger.SetWatched( kName, false );
        mDebugger.Resume( LuaResume::eContinue );
    }

    auto DebugAdapter::Update() -> void {
        if ( !mConnection ) {
            return;
        }

        for ( const auto &message: mConnection->TakeMessages() ) {
            const auto request = Json::parse( message, nullptr, false );

            if ( request.is_object() && request.value( "type", "" ) == "request" ) {
                Answer( request );
            }
        }

        if ( !mConnection->IsConnected() ) {
            Forget();
        }

        if ( mIsInitialized ) {
            TellChanges();
        }
    }

    auto DebugAdapter::Send( Json message ) -> void {
        message["seq"] = ++mSequence;
        const auto text{ message.dump( -1, ' ', false, Json::error_handler_t::replace ) };
        mConnection->Send( "Content-Length: " + std::to_string( text.size() ) + "\r\n\r\n" + text );
    }

    auto DebugAdapter::SendEvent( const std::string &name, Json body ) -> void {
        Send( { { "type", "event" }, { "event", name }, { "body", std::move( body ) } } );
    }

    auto DebugAdapter::GetHandlers() -> const std::map<std::string, Handler> & {
        static const std::map<std::string, Handler> kHandlers{
            { "initialize", &DebugAdapter::OnInitialize },
            { "launch", &DebugAdapter::OnNothing },
            { "attach", &DebugAdapter::OnNothing },
            { "configurationDone", &DebugAdapter::OnNothing },
            { "setBreakpoints", &DebugAdapter::OnSetBreakpoints },
            { "setExceptionBreakpoints", &DebugAdapter::OnSetExceptionBreakpoints },
            { "threads", &DebugAdapter::OnThreads },
            { "stackTrace", &DebugAdapter::OnStackTrace },
            { "scopes", &DebugAdapter::OnScopes },
            { "variables", &DebugAdapter::OnVariables },
            { "evaluate", &DebugAdapter::OnEvaluate },
            { "continue", &DebugAdapter::OnContinue },
            { "next", &DebugAdapter::OnNext },
            { "stepIn", &DebugAdapter::OnStepIn },
            { "stepOut", &DebugAdapter::OnStepOut },
            { "pause", &DebugAdapter::OnPause },
            { "disconnect", &DebugAdapter::OnDisconnect },
        };

        return kHandlers;
    }

    auto DebugAdapter::Answer( const Json &request ) -> void {
        const auto command{ request.value( "command", std::string{} ) };
        Json response = {
            { "type", "response" },
            { "request_seq", request.value( "seq", 0 ) },
            { "command", command },
            { "success", true },
        };

        try {
            const auto handler{ GetHandlers().find( command ) };

            if ( handler == GetHandlers().end() ) {
                throw std::runtime_error{ "Mikoto doesn't know \"" + command + "\"." };
            }

            const auto arguments{ request.find( "arguments" ) };
            response["body"] = ( this->*handler->second )( arguments != request.end() && arguments->is_object() ? *arguments : Json::object() );
        } catch ( const std::exception &error ) {
            response["success"] = false;
            response["message"] = error.what();
        }

        Send( std::move( response ) );

        // The client sends its breakpoints after this one.
        if ( command == "initialize" ) {
            mIsInitialized = true;
            mStopCount = mDebugger.GetStopCount();
            mDebugger.SetWatched( kName, true );
            SendEvent( "initialized" );
        }
    }

    auto DebugAdapter::TellChanges() -> void {
        const auto *stop{ mDebugger.GetStop() };

        if ( stop && ( !mWasStopped || mStopCount != mDebugger.GetStopCount() ) ) {
            static constexpr std::array<cstr, 4> kReasons{ "breakpoint", "step", "pause", "exception" };
            SendEvent( "stopped", {
                { "reason", kReasons[static_cast<usize>( stop->mReason )] },
                { "threadId", kThread },
                { "allThreadsStopped", true },
                { "text", stop->mMessage },
            } );
        }
        else if ( !stop && mWasStopped ) {
            SendEvent( "continued", { { "threadId", kThread }, { "allThreadsContinued", true } } );
        }

        mWasStopped = stop != nullptr;
        mStopCount = mDebugger.GetStopCount();

        for ( auto &[key, known]: mBreakpoints ) {
            for ( const auto &breakpoint: mDebugger.GetBreakpoints( known.mFile ) ) {
                if ( breakpoint.mLine == known.mLine && breakpoint.mPlace != known.mPlace ) {
                    known.mPlace = breakpoint.mPlace;
                    SendEvent( "breakpoint", {
                        { "reason", "changed" },
                        { "breakpoint", { { "id", known.mId }, { "verified", true }, { "line", known.mPlace - 1 + mFirstLine } } },
                    } );
                }
            }
        }
    }

    // ---------------------------------------------------------------- Requests

    auto DebugAdapter::OnInitialize( const Json &arguments ) -> Json {
        mFirstLine = arguments.value( "linesStartAt1", true ) ? 1 : 0;

        return {
            { "supportsConfigurationDoneRequest", true },
            { "supportsEvaluateForHovers", true },
            { "exceptionBreakpointFilters", Json::array( { {
                { "filter", "uncaught" },
                { "label", "Errors that nobody catches" },
                { "default", true },
            } } ) },
        };
    }

    auto DebugAdapter::OnNothing( const Json & ) -> Json {
        return Json::object();
    }

    auto DebugAdapter::GetBreakpointId( const std::string &file, const i32 line ) -> u32 {
        auto &known{ mBreakpoints[file + ":" + std::to_string( line )] };

        if ( known.mId == 0 ) {
            known = { .mId = ++mNextBreakpoint, .mFile = file, .mLine = line };
        }

        return known.mId;
    }

    auto DebugAdapter::OnSetBreakpoints( const Json &arguments ) -> Json {
        const auto path{ arguments.at( "source" ).value( "path", std::string{} ) };

        if ( path.empty() ) {
            throw std::runtime_error{ "Breakpoints need a file." };
        }

        std::vector<i32> lines{};

        for ( const auto &breakpoint: arguments.value( "breakpoints", Json::array() ) ) {
            lines.push_back( breakpoint.at( "line" ).get<i32>() + 1 - mFirstLine );
        }

        mDebugger.SetBreakpoints( path, lines );

        // In the order of the request, also where two are at one line.
        const auto &placed{ mDebugger.GetBreakpoints( path ) };
        auto answers = Json::array();

        for ( const auto line: lines ) {
            const auto found{ std::find_if( placed.begin(), placed.end(), [line]( const scripting::LuaBreakpoint &breakpoint ) { return breakpoint.mLine == line; } ) };
            const auto place{ found != placed.end() ? found->mPlace : 0 };
            const auto id{ GetBreakpointId( LuaDebugger::NormalizeFile( path ), line ) };
            mBreakpoints[LuaDebugger::NormalizeFile( path ) + ":" + std::to_string( line )].mPlace = place;
            Json answer = { { "id", id }, { "verified", place > 0 }, { "line", ( place > 0 ? place : line ) - 1 + mFirstLine } };

            if ( place == 0 ) {
                answer["message"] = "The game hasn't loaded this script yet.";
            }

            answers.push_back( std::move( answer ) );
        }

        return { { "breakpoints", std::move( answers ) } };
    }

    auto DebugAdapter::OnSetExceptionBreakpoints( const Json &arguments ) -> Json {
        const auto filters{ arguments.value( "filters", std::vector<std::string>{} ) };
        mDebugger.SetStopsAtErrors( !filters.empty() );
        return Json::object();
    }

    auto DebugAdapter::OnThreads( const Json & ) -> Json {
        return { { "threads", Json::array( { { { "id", kThread }, { "name", "Scripts" } } } ) } };
    }

    auto DebugAdapter::OnStackTrace( const Json & ) -> Json {
        auto frames = Json::array();

        if ( const auto *stop{ mDebugger.GetStop() } ) {
            for ( usize index{}; index < stop->mFrames.size(); ++index ) {
                const auto &frame{ stop->mFrames[index] };
                frames.push_back( {
                    { "id", kFirstFrame + index },
                    { "name", frame.mFunction.empty() ? "script" : frame.mFunction },
                    { "line", frame.mLine - 1 + mFirstLine },
                    { "column", mFirstLine },
                    { "source", { { "name", frame.mFile.substr( frame.mFile.rfind( '/' ) + 1 ) }, { "path", frame.mFile } } },
                } );
            }
        }

        const auto count{ frames.size() };
        return { { "stackFrames", std::move( frames ) }, { "totalFrames", count } };
    }

    auto DebugAdapter::OnScopes( const Json &arguments ) -> Json {
        return { { "scopes", Json::array( { {
            { "name", "Variables" },
            { "presentationHint", "locals" },
            { "variablesReference", arguments.at( "frameId" ) },
            { "expensive", false },
        } } ) } };
    }

    auto DebugAdapter::OnVariables( const Json &arguments ) -> Json {
        const auto reference{ arguments.at( "variablesReference" ).get<u32>() };
        const auto variables{ reference >= kFirstFrame ? mDebugger.GetVariables( reference - kFirstFrame ) : mDebugger.GetChildren( reference ) };
        auto answers = Json::array();

        for ( const auto &variable: variables ) {
            answers.push_back( {
                { "name", variable.mName },
                { "value", variable.mValue },
                { "type", variable.mType },
                { "variablesReference", variable.mChildren },
            } );
        }

        return { { "variables", std::move( answers ) } };
    }

    auto DebugAdapter::OnEvaluate( const Json &arguments ) -> Json {
        if ( !mDebugger.IsStopped() ) {
            throw std::runtime_error{ "The scripts run. Stop them first." };
        }

        const auto frame{ arguments.value( "frameId", kFirstFrame ) };
        const auto value{ mDebugger.Evaluate( frame - kFirstFrame, arguments.at( "expression" ).get<std::string>() ) };

        if ( value.mType.empty() ) {
            throw std::runtime_error{ value.mValue };
        }

        return { { "result", value.mValue }, { "type", value.mType }, { "variablesReference", value.mChildren } };
    }

    // The client asked for it, so nobody has to tell it.
    auto DebugAdapter::GoOn( const LuaResume how ) -> void {
        mDebugger.Resume( how );
        mWasStopped = false;
    }

    auto DebugAdapter::OnContinue( const Json & ) -> Json {
        GoOn( LuaResume::eContinue );
        return { { "allThreadsContinued", true } };
    }

    auto DebugAdapter::OnNext( const Json & ) -> Json {
        GoOn( LuaResume::eStepOver );
        return Json::object();
    }

    auto DebugAdapter::OnStepIn( const Json & ) -> Json {
        GoOn( LuaResume::eStepInto );
        return Json::object();
    }

    auto DebugAdapter::OnStepOut( const Json & ) -> Json {
        GoOn( LuaResume::eStepOut );
        return Json::object();
    }

    auto DebugAdapter::OnPause( const Json & ) -> Json {
        mDebugger.Pause();
        return Json::object();
    }

    // The game goes on without the client. Its breakpoints are in the editor as well, and stay there.
    auto DebugAdapter::OnDisconnect( const Json & ) -> Json {
        Forget();
        return Json::object();
    }
}// namespace mikoto::editor
