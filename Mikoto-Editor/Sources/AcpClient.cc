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


#include <array>

#include <EASTL/algorithm.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <chrono>
#include <cwchar>
#include <utility>

#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>

#include <fmt/format.h>

#include <Core/Platform.hh>

#include <Logging/Logger.hh>

#include <Mcp/AcpClient.hh>
#include <Mcp/McpProtocol.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <Platform/Windows/Windows.hh>
#endif

namespace mikoto::editor::acp {

    static constexpr core::usize kReadChunk{ 16 * 1024 };
    static constexpr core::usize kDetailLimit{ 2000 };
    static constexpr core::usize kErrorTailLines{ 8 };
    static constexpr core::i32 kMethodNotFound{ -32601 };
    static constexpr char kLineEnd{ '\n' };

    static auto Truncate( std::string text ) -> std::string {
        if ( text.size() > kDetailLimit ) {
            text.resize( kDetailLimit );
            text += "…";
        }

        return text;
    }

    // The text of a content block, or of the content blocks of a tool call.
    static auto GetText( const nlohmann::json& content ) -> std::string {
        if ( content.is_array() ) {
            std::string text{};

            for ( const auto& item: content ) {
                const auto part{ GetText( item ) };
                text += text.empty() || part.empty() ? part : "\n" + part;
            }

            return text;
        }

        const auto type{ mcp::GetMember<std::string>( content, "type", {} ) };

        if ( type == "text" ) {
            return mcp::GetMember<std::string>( content, "text", {} );
        }

        if ( type == "content" ) {
            return GetText( mcp::GetMember<nlohmann::json>( content, "content", nullptr ) );
        }

        if ( type == "diff" ) {
            return fmt::format( "Edited {}", mcp::GetMember<std::string>( content, "path", {} ) );
        }

        return {};
    }

    static auto GetCurrentSecond() -> core::i64 {
        return std::chrono::duration_cast<std::chrono::seconds>( std::chrono::system_clock::now().time_since_epoch() ).count();
    }

    // The values of a tool's input, without their names: enough to tell calls apart.
    static auto Summarize( const nlohmann::json& input ) -> std::string {
        static constexpr core::usize kLongest{ 80 };
        std::string summary{};

        if ( !input.is_object() ) {
            return summary;
        }

        for ( const auto& value: input ) {
            if ( value.is_string() || value.is_number() ) {
                summary += summary.empty() ? "" : ", ";
                summary += value.is_string() ? value.get<std::string>() : value.dump();
            }
        }

        // One line, cut between two characters.
        summary = summary.substr( 0, summary.find( kLineEnd ) );

        if ( summary.size() > kLongest ) {
            auto end{ kLongest };

            while ( end > 0 && ( static_cast<core::u8>( summary[end] ) & 0xC0 ) == 0x80 ) {
                --end;
            }

            summary.resize( end );
            summary += "…";
        }

        return summary;
    }

    // Paths as UTF-8 text, for JSON and for SDL.
    static auto ToUtf8( const std::filesystem::path& path ) -> std::string {
        const auto text{ path.u8string() };
        return std::string{ reinterpret_cast<const char*>( text.data() ), text.size() };
    }

#if defined( MIKOTO_PLATFORM_WINDOWS )
    static constexpr const wchar_t* kMachineEnvironmentKey{ L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment" };
    static constexpr const wchar_t* kUserEnvironmentKey{ L"Environment" };
    static constexpr const wchar_t* kPathValue{ L"Path" };
    static constexpr eastl::string_view kPathVariable{ "PATH" };
    static constexpr char kPathSeparator{ ';' };

    // A PATH saved in the registry, with its %VARIABLES% expanded; empty when there is none.
    static auto ReadSavedPath( const HKEY root, const wchar_t* key ) -> eastl::string {
        constexpr DWORD kFlags{ RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND };
        DWORD bytes{};

        if ( RegGetValueW( root, key, kPathValue, kFlags, nullptr, nullptr, &bytes ) != ERROR_SUCCESS ) {
            return {};
        }

        std::wstring saved( bytes / sizeof( wchar_t ), L'\0' );

        if ( RegGetValueW( root, key, kPathValue, kFlags, nullptr, saved.data(), &bytes ) != ERROR_SUCCESS ) {
            return {};
        }

        saved.resize( std::wcslen( saved.c_str() ) );

        std::wstring expanded( ExpandEnvironmentStringsW( saved.c_str(), nullptr, 0 ), L'\0' );
        ExpandEnvironmentStringsW( saved.c_str(), expanded.data(), static_cast<DWORD>( expanded.size() ) );
        expanded.resize( std::wcslen( expanded.c_str() ) );

        const auto text{ std::filesystem::path{ expanded }.u8string() };
        return eastl::string{ reinterpret_cast<const char*>( text.data() ), text.size() };
    }

    // The editor keeps the environment it started with, so a tool installed since ( Node.js, an agent's CLI )
    // is missing from its PATH. Agents get the PATH saved for the machine and the user, as a new terminal would,
    // followed by the inherited one for what the editor's own launcher added.
    static auto MakeAgentEnvironment() -> SDL_Environment* {
        auto* environment{ SDL_CreateEnvironment( true ) };

        if ( !environment ) {
            return nullptr;
        }

        // Windows names it Path, PATH or path: keep whichever the editor has so the block holds one entry.
        eastl::string name{ kPathVariable.data(), kPathVariable.size() };

        if ( auto** variables{ SDL_GetEnvironmentVariables( environment ) } ) {
            for ( auto** variable{ variables }; *variable; ++variable ) {
                const eastl::string_view entry{ *variable };
                const auto key{ entry.substr( 0, entry.find( '=' ) ) };

                if ( key.size() == kPathVariable.size() && SDL_strncasecmp( key.data(), kPathVariable.data(), key.size() ) == 0 ) {
                    name.assign( key.data(), key.size() );
                    break;
                }
            }

            SDL_free( variables );
        }

        eastl::string path{};

        for ( const auto& part: { ReadSavedPath( HKEY_LOCAL_MACHINE, kMachineEnvironmentKey ), ReadSavedPath( HKEY_CURRENT_USER, kUserEnvironmentKey ) } ) {
            if ( !part.empty() ) {
                path += part;
                path += kPathSeparator;
            }
        }

        if ( const auto* inherited{ SDL_GetEnvironmentVariable( environment, name.c_str() ) } ) {
            path += inherited;
        }

        ( void )SDL_SetEnvironmentVariable( environment, name.c_str(), path.c_str(), true );
        return environment;
    }
#else
    // Elsewhere agents run with the editor's own environment.
    static auto MakeAgentEnvironment() -> SDL_Environment* {
        return nullptr;
    }
#endif

    AcpClient::~AcpClient() {
        Stop();
    }

    auto AcpClient::Start( const AgentLaunch& launch ) -> bool {
        Stop();
        mLaunch = launch;

        if ( launch.mCommand.empty() ) {
            Fail( "This agent has no command: set it in the agent menu." );
            return false;
        }

        const auto properties{ SDL_CreateProperties() };
        const auto folder{ ToUtf8( launch.mFolder ) };

        // Launchers such as npx are scripts: the line runs through the shell, as in a terminal.
#if defined( _WIN32 )
        const auto commandLine{ fmt::format( "cmd.exe /d /s /c \"{}\"", launch.mCommand ) };
        const std::array<const char*, 6> arguments{ "cmd.exe", "/d", "/s", "/c", launch.mCommand.c_str(), nullptr };
        SDL_SetStringProperty( properties, SDL_PROP_PROCESS_CREATE_CMDLINE_STRING, commandLine.c_str() );
#else
        const std::array<const char*, 4> arguments{ "/bin/sh", "-c", launch.mCommand.c_str(), nullptr };
#endif

        SDL_SetPointerProperty( properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, const_cast<const char**>( arguments.data() ) );
        SDL_SetNumberProperty( properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP );
        SDL_SetNumberProperty( properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP );
        SDL_SetNumberProperty( properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_APP );

        // Without a window of its own, also when the editor has no console to share.
        SDL_SetBooleanProperty( properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true );

        if ( !folder.empty() ) {
            SDL_SetStringProperty( properties, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, folder.c_str() );
        }

        auto* environment{ MakeAgentEnvironment() };

        if ( environment ) {
            SDL_SetPointerProperty( properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment );
        }

        mProcess = SDL_CreateProcessWithProperties( properties );
        SDL_DestroyProperties( properties );

        if ( environment ) {
            SDL_DestroyEnvironment( environment );
        }

        if ( !mProcess ) {
            Fail( fmt::format( "Cannot start \"{}\": {}", launch.mCommand, SDL_GetError() ) );
            return false;
        }

        mState = AgentState::eStarting;

        Request( "initialize",
            {
                { "protocolVersion", kProtocolVersion },
                { "clientCapabilities", { { "fs", { { "readTextFile", false }, { "writeTextFile", false } } }, { "terminal", false } } },
                { "clientInfo", { { "name", mcp::kServerName }, { "title", mcp::kServerTitle }, { "version", mcp::kServerVersion } } },
            },
            [this]( const nlohmann::json& result, const nlohmann::json& error ) {
                if ( !error.is_null() ) {
                    Fail( fmt::format( "The agent did not start: {}", mcp::GetMember<std::string>( error, "message", "unknown error" ) ) );
                    return;
                }

                const auto info = mcp::GetMember<nlohmann::json>( result, "agentInfo", nlohmann::json::object() );
                mAgentTitle = mcp::GetMember<std::string>( info, "title", mcp::GetMember<std::string>( info, "name", {} ) );
                OpenSession( mcp::GetMember<nlohmann::json>( result, "agentCapabilities", nlohmann::json::object() ) );
            } );

        return true;
    }

    auto AcpClient::OpenSession( const nlohmann::json& capabilities ) -> void {
        const auto mcpCapabilities = mcp::GetMember<nlohmann::json>( capabilities, "mcpCapabilities", nlohmann::json::object() );
        const bool http{ mcp::GetMember<bool>( mcpCapabilities, "http", false ) };
        mCanSeePictures = mcp::GetMember<bool>( mcp::GetMember<nlohmann::json>( capabilities, "promptCapabilities", nlohmann::json::object() ), "image", false );

        if ( !http && !mLaunch.mHttpServers.empty() ) {
            AddEntry( ChatEntry::Kind::eNotice, "This agent cannot reach MCP servers over HTTP: it works without the editor's tools." );
        }

        const nlohmann::json params{
            { "cwd", ToUtf8( mLaunch.mFolder ) },
            { "mcpServers", http ? mLaunch.mHttpServers : nlohmann::json::array() },
        };

        Request( "session/new", params, [this]( const nlohmann::json& result, const nlohmann::json& error ) {
            if ( !error.is_null() ) {
                Fail( fmt::format( "The agent refused the session ( sign in to it in a terminal first? ): {}", mcp::GetMember<std::string>( error, "message", "unknown error" ) ) );
                return;
            }

            mSessionId = mcp::GetMember<std::string>( result, "sessionId", {} );
            mState = AgentState::eReady;

            // Configuration options include the modes, for those who know them.
            if ( const auto options = mcp::GetMember<nlohmann::json>( result, "configOptions", nullptr ); options.is_array() ) {
                ReadOptions( options );
            }
            else {
                ReadModes( mcp::GetMember<nlohmann::json>( result, "modes", nullptr ) );
            }
        } );
    }

    auto AcpClient::Stop() -> void {
        if ( mProcess ) {
            // By force: asked politely, SDL sends Ctrl+Break on Windows, which ends everyone in the console, the editor too.
            SDL_KillProcess( mProcess, true );
            SDL_DestroyProcess( mProcess );
            mProcess = nullptr;
        }

        mPending.clear();
        mPermissions.clear();
        mOutput.clear();
        mErrors.clear();
        mErrorTail.clear();
        mInput.clear();
        mSessionId.clear();
        mOptions.clear();
        mCanSeePictures = false;

        if ( mState != AgentState::eFailed ) {
            mState = AgentState::eStopped;
        }
    }

    auto AcpClient::Update() -> void {
        if ( !mProcess ) {
            return;
        }

        ReadPipe( false );
        ReadPipe( true );
        FlushInput();

        if ( SDL_WaitProcess( mProcess, false, nullptr ) ) {
            ReadPipe( false );
            ReadPipe( true );
            SDL_DestroyProcess( mProcess );
            mProcess = nullptr;

            // A last line without its line end is still part of why it stopped.
            if ( !mErrors.empty() ) {
                KeepErrorLine( { mErrors.data(), mErrors.size() } );
                mErrors.clear();
            }

            // A chat entry's text stays std::string: entries are saved as JSON.
            std::string message{ "The agent exited." };

            for ( const auto& line: mErrorTail ) {
                message += kLineEnd;
                message.append( line.data(), line.size() );
            }

            mErrorTail.clear();
            Fail( std::move( message ) );
        }
    }

    auto AcpClient::ReadPipe( const bool errors ) -> void {
        auto* stream{ errors ? static_cast<SDL_IOStream*>( SDL_GetPointerProperty( SDL_GetProcessProperties( mProcess ), SDL_PROP_PROCESS_STDERR_POINTER, nullptr ) )
                             : SDL_GetProcessOutput( mProcess ) };

        if ( !stream ) {
            return;
        }

        auto& buffer{ errors ? mErrors : mOutput };
        std::array<char, kReadChunk> chunk{};

        // The pipes do not block: a read returns 0 once nothing more is waiting.
        while ( const auto size{ SDL_ReadIO( stream, chunk.data(), chunk.size() ) } ) {
            buffer.append( chunk.data(), size );
        }

        for ( auto end{ buffer.find( kLineEnd ) }; end != std::string::npos; end = buffer.find( kLineEnd ) ) {
            const auto line{ buffer.substr( 0, end ) };
            buffer.erase( 0, end + 1 );

            if ( errors ) {
                // What agents print to stderr is their log; it goes to the console.
                if ( !line.empty() ) {
                    MKT_CORE_LOGGER_DEBUG( "Assistant agent: {}", line );
                    KeepErrorLine( { line.data(), line.size() } );
                }
            }
            else {
                HandleLine( line );
            }
        }
    }

    auto AcpClient::KeepErrorLine( eastl::string_view line ) -> void {
        if ( mErrorTail.size() == kErrorTailLines ) {
            mErrorTail.erase( mErrorTail.begin() );
        }

        // Windows pipes end lines with \r\n.
        if ( line.ends_with( '\r' ) ) {
            line.remove_suffix( 1 );
        }

        mErrorTail.emplace_back( line.data(), line.size() );
    }

    auto AcpClient::FlushInput() -> void {
        auto* stream{ mProcess ? SDL_GetProcessInput( mProcess ) : nullptr };

        if ( !stream || mInput.empty() ) {
            return;
        }

        // The pipe does not block: what it cannot take now waits for the next frame. No flush: on
        // Windows flushing a pipe waits until the agent has read everything, freezing the editor.
        const auto written{ SDL_WriteIO( stream, mInput.data(), mInput.size() ) };
        mInput.erase( 0, written );
    }

    auto AcpClient::Send( nlohmann::json message ) -> void {
        message["jsonrpc"] = "2.0";
        mInput += message.dump();
        mInput += kLineEnd;
        FlushInput();
    }

    auto AcpClient::Request( const std::string_view method, nlohmann::json params, ResponseHandler handler ) -> void {
        const auto id{ mNextId++ };
        mPending[id] = std::move( handler );
        Send( { { "id", id }, { "method", method }, { "params", std::move( params ) } } );
    }

    auto AcpClient::Respond( const nlohmann::json& id, nlohmann::json result ) -> void {
        Send( { { "id", id }, { "result", std::move( result ) } } );
    }

    auto AcpClient::RespondError( const nlohmann::json& id, const core::i32 code, const std::string_view message ) -> void {
        Send( { { "id", id }, { "error", { { "code", code }, { "message", message } } } } );
    }

    auto AcpClient::HandleLine( const std::string_view line ) -> void {
        nlohmann::json message{};

        try {
            message = nlohmann::json::parse( line );
        } catch ( const nlohmann::json::parse_error& ) {
            // Some agents print banners on stdout: anything but JSON is their log.
            MKT_CORE_LOGGER_DEBUG( "Assistant agent: {}", std::string{ line } );
            return;
        }

        const bool hasMethod{ message.contains( "method" ) };
        const bool hasId{ message.contains( "id" ) };

        if ( hasMethod && hasId ) {
            HandleAgentRequest( message );
            return;
        }

        if ( hasMethod ) {
            if ( mcp::GetMember<std::string>( message, "method", {} ) == "session/update" ) {
                HandleUpdate( mcp::GetMember<nlohmann::json>( mcp::GetMember<nlohmann::json>( message, "params", nlohmann::json::object() ), "update", nlohmann::json::object() ) );
            }

            return;
        }

        if ( !hasId || !message["id"].is_number_integer() ) {
            return;
        }

        const auto pending{ mPending.find( message["id"].get<core::i64>() ) };

        if ( pending == mPending.end() ) {
            return;
        }

        auto handler{ std::move( pending->second ) };
        mPending.erase( pending );
        handler( mcp::GetMember<nlohmann::json>( message, "result", nullptr ), mcp::GetMember<nlohmann::json>( message, "error", nullptr ) );
    }

    auto AcpClient::HandleAgentRequest( const nlohmann::json& message ) -> void {
        const auto method{ mcp::GetMember<std::string>( message, "method", {} ) };
        const auto params = mcp::GetMember<nlohmann::json>( message, "params", nlohmann::json::object() );

        if ( method != "session/request_permission" ) {
            // The editor offers no file system or terminal: agents use their own, and the editor's MCP tools.
            RespondError( message["id"], kMethodNotFound, fmt::format( "The Mikoto editor does not offer {}.", method ) );
            return;
        }

        const auto toolCall = mcp::GetMember<nlohmann::json>( params, "toolCall", nlohmann::json::object() );
        PermissionRequest request{
            .mRequestId = message["id"],
            .mTitle = mcp::GetMember<std::string>( toolCall, "title", "The agent asks to use a tool." ),
            .mDetail = Truncate( mcp::GetMember<nlohmann::json>( toolCall, "rawInput", nullptr ).is_null() ? GetText( mcp::GetMember<nlohmann::json>( toolCall, "content", nullptr ) )
                                                                                                             : toolCall["rawInput"].dump( 2 ) ),
        };

        for ( const auto& option: mcp::GetMember<nlohmann::json>( params, "options", nlohmann::json::array() ) ) {
            request.mOptions.push_back( {
                .mId = mcp::GetMember<std::string>( option, "optionId", {} ),
                .mName = mcp::GetMember<std::string>( option, "name", {} ),
                .mKind = mcp::GetMember<std::string>( option, "kind", {} ),
            } );
        }

        mPermissions.push_back( std::move( request ) );
    }

    auto AcpClient::HandleUpdate( const nlohmann::json& update ) -> void {
        const auto kind{ mcp::GetMember<std::string>( update, "sessionUpdate", {} ) };

        if ( kind == "agent_message_chunk" ) {
            AppendChunk( ChatEntry::Kind::eAgent, update );
        }
        else if ( kind == "agent_thought_chunk" ) {
            AppendChunk( ChatEntry::Kind::eThought, update );
        }
        else if ( kind == "tool_call" ) {
            ChatEntry entry{
                .mKind = ChatEntry::Kind::eTool,
                .mText = mcp::GetMember<std::string>( update, "title", "Tool call" ),
                .mToolId = mcp::GetMember<std::string>( update, "toolCallId", {} ),
                .mToolKind = mcp::GetMember<std::string>( update, "kind", "other" ),
                .mStatus = mcp::GetMember<std::string>( update, "status", "pending" ),
                .mTime = GetCurrentSecond(),
            };

            const auto input = mcp::GetMember<nlohmann::json>( update, "rawInput", nullptr );
            entry.mInput = Summarize( input );
            entry.mDetail = Truncate( input.is_null() ? GetText( mcp::GetMember<nlohmann::json>( update, "content", nullptr ) ) : input.dump( 2 ) );
            mEntries.push_back( std::move( entry ) );
        }
        else if ( kind == "tool_call_update" ) {
            const auto id{ mcp::GetMember<std::string>( update, "toolCallId", {} ) };

            for ( auto entry{ mEntries.rbegin() }; entry != mEntries.rend(); ++entry ) {
                if ( entry->mKind != ChatEntry::Kind::eTool || entry->mToolId != id ) {
                    continue;
                }

                entry->mStatus = mcp::GetMember<std::string>( update, "status", entry->mStatus );
                entry->mText = mcp::GetMember<std::string>( update, "title", entry->mText );

                // Some agents only know the input after they announced the call.
                if ( auto input{ Summarize( mcp::GetMember<nlohmann::json>( update, "rawInput", nullptr ) ) }; !input.empty() ) {
                    entry->mInput = std::move( input );
                }

                if ( const auto text{ GetText( mcp::GetMember<nlohmann::json>( update, "content", nullptr ) ) }; !text.empty() ) {
                    entry->mDetail = Truncate( text );
                }

                break;
            }
        }
        else if ( kind == "config_option_update" ) {
            ReadOptions( mcp::GetMember<nlohmann::json>( update, "configOptions", nlohmann::json::array() ) );
        }
        else if ( kind == "current_mode_update" ) {
            for ( auto& option: mOptions ) {
                if ( option.mSource == SessionOption::Source::eMode ) {
                    option.mValue = mcp::GetMember<std::string>( update, "currentModeId", option.mValue );
                }
            }
        }
        else if ( kind == "plan" ) {
            std::string plan{};

            for ( const auto& step: mcp::GetMember<nlohmann::json>( update, "entries", nlohmann::json::array() ) ) {
                const auto status{ mcp::GetMember<std::string>( step, "status", "pending" ) };
                // A Markdown task list: [x] done, [~] in progress, [ ] to do.
                plan += fmt::format( "- {} {}\n", status == "completed" ? "[x]" : status == "in_progress" ? "[~]" : "[ ]", mcp::GetMember<std::string>( step, "content", {} ) );
            }

            // The agent sends the whole plan each time: the latest replaces the one shown.
            if ( !mEntries.empty() && mEntries.back().mKind == ChatEntry::Kind::ePlan ) {
                mEntries.back().mText = plan;
            }
            else {
                AddEntry( ChatEntry::Kind::ePlan, plan );
            }
        }
    }

    auto AcpClient::AppendChunk( const ChatEntry::Kind kind, const nlohmann::json& update ) -> void {
        const auto text{ GetText( mcp::GetMember<nlohmann::json>( update, "content", nullptr ) ) };
        const auto messageId{ mcp::GetMember<std::string>( update, "messageId", {} ) };

        if ( !mEntries.empty() && mEntries.back().mKind == kind && mEntries.back().mMessageId == messageId ) {
            mEntries.back().mText += text;
            return;
        }

        mEntries.push_back( { .mKind = kind, .mText = text, .mTime = GetCurrentSecond(), .mMessageId = messageId } );
    }

    // https://agentclientprotocol.com/protocol/v1/session-config-options
    auto AcpClient::ReadOptions( const nlohmann::json& options ) -> void {
        mOptions.clear();

        const auto addChoice{ []( SessionOption& option, const nlohmann::json& choice ) {
            option.mChoices.push_back( {
                .mValue = mcp::GetMember<std::string>( choice, "value", {} ),
                .mName = mcp::GetMember<std::string>( choice, "name", {} ),
                .mHelp = mcp::GetMember<std::string>( choice, "description", {} ),
            } );
        } };

        for ( const auto& entry: options ) {
            // Only lists: the client doesn't announce that it knows switches.
            if ( mcp::GetMember<std::string>( entry, "type", {} ) != "select" ) {
                continue;
            }

            SessionOption option{
                .mId = mcp::GetMember<std::string>( entry, "id", {} ),
                .mName = mcp::GetMember<std::string>( entry, "name", {} ),
                .mHelp = mcp::GetMember<std::string>( entry, "description", {} ),
                .mValue = mcp::GetMember<std::string>( entry, "currentValue", {} ),
            };

            // Either choices, or groups of them.
            for ( const auto& choice: mcp::GetMember<nlohmann::json>( entry, "options", nlohmann::json::array() ) ) {
                if ( !choice.contains( "group" ) ) {
                    addChoice( option, choice );
                    continue;
                }

                for ( const auto& member: mcp::GetMember<nlohmann::json>( choice, "options", nlohmann::json::array() ) ) {
                    addChoice( option, member );
                }
            }

            mOptions.push_back( std::move( option ) );
        }
    }

    // https://agentclientprotocol.com/protocol/v1/session-modes
    auto AcpClient::ReadModes( const nlohmann::json& modes ) -> void {
        mOptions.clear();

        if ( !modes.is_object() ) {
            return;
        }

        SessionOption option{
            .mId = "mode",
            .mName = "Mode",
            .mValue = mcp::GetMember<std::string>( modes, "currentModeId", {} ),
            .mSource = SessionOption::Source::eMode,
        };

        for ( const auto& mode: mcp::GetMember<nlohmann::json>( modes, "availableModes", nlohmann::json::array() ) ) {
            option.mChoices.push_back( {
                .mValue = mcp::GetMember<std::string>( mode, "id", {} ),
                .mName = mcp::GetMember<std::string>( mode, "name", {} ),
                .mHelp = mcp::GetMember<std::string>( mode, "description", {} ),
            } );
        }

        mOptions.push_back( std::move( option ) );
    }

    auto AcpClient::SetOption( const std::string_view id, const std::string_view value ) -> void {
        const auto option{ eastl::find_if( mOptions.begin(), mOptions.end(), [&]( const SessionOption& candidate ) { return candidate.mId == id; } ) };

        if ( option == mOptions.end() || option->mValue == value ) {
            return;
        }

        const bool isMode{ option->mSource == SessionOption::Source::eMode };
        const auto previous{ std::exchange( option->mValue, std::string{ value } ) };
        const nlohmann::json params = isMode
            ? nlohmann::json{ { "sessionId", mSessionId }, { "modeId", value } }
            : nlohmann::json{ { "sessionId", mSessionId }, { "configId", id }, { "value", value } };

        Request( isMode ? "session/set_mode" : "session/set_config_option", params,
            [this, id = std::string{ id }, previous]( const nlohmann::json& result, const nlohmann::json& error ) {
                if ( const auto options = mcp::GetMember<nlohmann::json>( result, "configOptions", nullptr ); options.is_array() ) {
                    ReadOptions( options );
                    return;
                }

                if ( error.is_null() ) {
                    return;
                }

                AddEntry( ChatEntry::Kind::eNotice, mcp::GetMember<std::string>( error, "message", "The agent refused this choice." ) );

                for ( auto& candidate: mOptions ) {
                    if ( candidate.mId == id ) {
                        candidate.mValue = previous;
                    }
                }
            } );
    }

    auto AcpClient::Prompt( const std::string_view text, const eastl::span<const Picture> pictures ) -> bool {
        if ( mState != AgentState::eReady || text.empty() ) {
            return false;
        }

        AddEntry( ChatEntry::Kind::eUser, std::string{ text } );
        mState = AgentState::eWorking;

        nlohmann::json prompt = nlohmann::json::array();
        prompt.push_back( { { "type", "text" }, { "text", text } } );

        if ( mCanSeePictures ) {
            for ( const auto& picture: pictures ) {
                prompt.push_back( { { "type", "image" }, { "mimeType", picture.mMimeType }, { "data", picture.mData } } );
            }
        }

        Request( "session/prompt", { { "sessionId", mSessionId }, { "prompt", std::move( prompt ) } }, [this]( const nlohmann::json& result, const nlohmann::json& error ) {
            if ( mState == AgentState::eWorking ) {
                mState = AgentState::eReady;
            }

            if ( !error.is_null() ) {
                AddEntry( ChatEntry::Kind::eError, mcp::GetMember<std::string>( error, "message", "The turn failed." ) );
                return;
            }

            const auto reason{ mcp::GetMember<std::string>( result, "stopReason", "end_turn" ) };

            if ( reason != "end_turn" ) {
                AddEntry( ChatEntry::Kind::eNotice, fmt::format( "The turn ended: {}.", reason ) );
            }
        } );

        return true;
    }

    auto AcpClient::Cancel() -> void {
        if ( mState != AgentState::eWorking ) {
            return;
        }

        for ( const auto& permission: mPermissions ) {
            Respond( permission.mRequestId, { { "outcome", { { "outcome", "cancelled" } } } } );
        }

        mPermissions.clear();
        Send( { { "method", "session/cancel" }, { "params", { { "sessionId", mSessionId } } } } );
    }

    auto AcpClient::AnswerPermission( const std::string_view optionId ) -> void {
        if ( mPermissions.empty() ) {
            return;
        }

        Respond( mPermissions.front().mRequestId, { { "outcome", { { "outcome", "selected" }, { "optionId", optionId } } } } );
        mPermissions.erase( mPermissions.begin() );
    }

    auto AcpClient::GetPermission() const -> const PermissionRequest* {
        return mPermissions.empty() ? nullptr : &mPermissions.front();
    }

    auto AcpClient::SetEntries( eastl::vector<ChatEntry> entries ) -> void {
        mEntries = std::move( entries );
    }

    auto AcpClient::AddEntry( const ChatEntry::Kind kind, std::string text ) -> void {
        mEntries.push_back( { .mKind = kind, .mText = std::move( text ), .mTime = GetCurrentSecond() } );
    }

    auto AcpClient::Fail( std::string message ) -> void {
        mState = AgentState::eFailed;
        AddEntry( ChatEntry::Kind::eError, std::move( message ) );
    }
}// namespace mikoto::editor::acp
