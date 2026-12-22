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
#include <cctype>
#include <string>

#include <EASTL/algorithm.h>

#include <fmt/format.h>

#include <Core/Core.hh>

#include <Logging/Logger.hh>

#if MIKOTO_MODULE_NETWORKING
#include <Networking/NetworkService.hh>
#include <Networking/Server.hh>
#endif

#include <Mcp/McpServer.hh>

namespace mikoto::editor::mcp {

    static constexpr core::u32 kStatusOk{ 200 };
    static constexpr core::u32 kStatusAccepted{ 202 };
    static constexpr core::u32 kStatusBadRequest{ 400 };
    static constexpr core::u32 kStatusUnauthorized{ 401 };
    static constexpr core::u32 kStatusForbidden{ 403 };
    static constexpr core::u32 kStatusNotFound{ 404 };
    static constexpr core::u32 kStatusMethodNotAllowed{ 405 };
    static constexpr core::u32 kStatusUnavailable{ 503 };

    // Requests beyond this wait in no queue: the agent is flooding the editor.
    static constexpr core::usize kMaxQueuedRequests{ 64 };

    // A tool call that runs longer answers with an error ( builds and Play starts take seconds ).
    static constexpr std::chrono::seconds kCallTimeout{ 300 };

    // A request whose client waits for approval longer is answered; the prompt stays.
    static constexpr std::chrono::seconds kApprovalTimeout{ 100 };

    static constexpr std::string_view kUnknownClient{ "unknown client" };
    static constexpr std::string_view kListToolGroups{ "list_tool_groups" };
    static constexpr std::string_view kDescribeTools{ "describe_tools" };
    static constexpr std::string_view kCallTool{ "call_tool" };
    static constexpr std::string_view kBearerPrefix{ "bearer " };
    static constexpr std::string_view kSchemeSeparator{ "://" };
    static constexpr std::array<std::string_view, 3> kLoopbackHosts{ "localhost", "127.0.0.1", "[::1]" };

    static auto GetReason( const core::u32 status ) -> std::string_view {
        switch ( status ) {
            case kStatusOk: return "OK";
            case kStatusAccepted: return "Accepted";
            case kStatusBadRequest: return "Bad Request";
            case kStatusUnauthorized: return "Unauthorized";
            case kStatusForbidden: return "Forbidden";
            case kStatusNotFound: return "Not Found";
            case kStatusMethodNotAllowed: return "Method Not Allowed";
            case kStatusUnavailable: return "Service Unavailable";
            default: return "Error";
        }
    }

    static auto ToLower( std::string text ) -> std::string {
        std::ranges::transform( text, text.begin(), []( const unsigned char letter ) { return static_cast<char>( std::tolower( letter ) ); } );
        return text;
    }

    static auto MakeErrorReply( const core::u32 status, const ErrorCode code, const std::string_view message ) -> Reply {
        return Reply{ .mStatus = status, .mBody = MakeError( nullptr, code, message ).dump() };
    }

#if MIKOTO_MODULE_NETWORKING
    /** @brief Carries MCP requests between the HTTP server's thread and the McpServer queue. */
    class HttpTransport final {
    public:
        HttpTransport( McpServer& server, network::NetworkService& network )
            : mHttp{ network } {
            // The 2026 revision has no GET stream; 2025 clients take 405 as "no stream offered".
            mHttp.Get( kEndpointPath, []( const network::HttpRequest&, network::HttpResponse& response ) {
                response.mStatus = "405";
                response.mReason = "Method Not Allowed";
            } );

            mHttp.PostDeferred( kEndpointPath, [&server]( const network::HttpRequest& request, network::HttpServer::Responder respond ) {
                Exchange exchange{ .mMethod = request.mMethod.c_str(), .mBody = std::string{ request.mBody.data(), request.mBody.size() } };

                for ( const auto& [name, value]: request.mHeaders ) {
                    exchange.mHeaders.emplace( ToLower( name.c_str() ), value.c_str() );
                }

                exchange.mRespond = [respond = std::move( respond )]( Reply reply ) {
                    network::HttpResponse response{
                        .mBody = eastl::string{ reply.mBody.data(), reply.mBody.size() },
                        .mStatus = eastl::string{ std::to_string( reply.mStatus ).c_str() },
                        .mReason = eastl::string{ GetReason( reply.mStatus ).data(), GetReason( reply.mStatus ).size() },
                    };

                    if ( !reply.mContentType.empty() && !reply.mBody.empty() ) {
                        response.mHeaders["Content-Type"] = reply.mContentType.c_str();
                    }

                    if ( !reply.mSessionId.empty() ) {
                        response.mHeaders["Mcp-Session-Id"] = reply.mSessionId.c_str();
                    }

                    respond( std::move( response ) );
                };

                server.Enqueue( std::move( exchange ) );
            } );
        }

        auto Stop() -> void {
            mHttp.Stop();
        }

        MKT_NODISCARD auto Listen( const core::u16 port ) -> bool {
            return mHttp.Listen( kLoopbackAddress, port );
        }

        MKT_NODISCARD auto IsListening() const -> bool {
            return mHttp.IsListening();
        }

    private:
        network::HttpServer mHttp;
    };
#else
    /** @brief No transport without the Networking module. */
    class HttpTransport final {
    public:
        auto Stop() -> void {}

        MKT_NODISCARD auto IsListening() const -> bool { return false; }
    };
#endif

    auto Exchange::GetHeader( const std::string_view name ) const -> eastl::optional<std::string> {
        const auto header{ mHeaders.find( std::string{ name } ) };
        return header == mHeaders.end() ? eastl::nullopt : eastl::optional<std::string>{ header->second };
    }

    McpServer::McpServer( Catalog& catalog )
        : mCatalog{ catalog }, mSessionToken{ MakeRandomToken() } {
        mSearchTools.push_back( Tool{
            .mName = std::string{ kListToolGroups },
            .mTitle = "List tool groups",
            .mDescription = "The editor's tools by group, by name only. Read this first, then describe_tools for the ones you need.",
            .mGroup = "Search",
            .mInputSchema = SchemaBuilder{}.Build(),
        } );

        mSearchTools.push_back( Tool{
            .mName = std::string{ kDescribeTools },
            .mTitle = "Describe tools",
            .mDescription = "The full descriptions and input schemas of tools, by name or by group.",
            .mGroup = "Search",
            .mInputSchema = SchemaBuilder{}
                                .Array( "names", "Tool names.", { { "type", "string" } } )
                                .String( "group", "A group from list_tool_groups." )
                                .Build(),
        } );

        mSearchTools.push_back( Tool{
            .mName = std::string{ kCallTool },
            .mTitle = "Call a tool",
            .mDescription = "Calls one of the editor's tools by name with its arguments, as describe_tools describes them.",
            .mGroup = "Search",
            .mAccess = ToolAccess::eExecute,
            .mInputSchema = SchemaBuilder{}
                                .String( "name", "The tool.", true )
                                .Object( "arguments", "Its arguments." )
                                .Build(),
        } );
    }

    McpServer::~McpServer() {
        Stop();
    }

    auto McpServer::Start( const ServerOptions& options ) -> bool {
        mOptions = options;

#if MIKOTO_MODULE_NETWORKING
        auto* network{ network::NetworkService::GetPtr() };

        if ( !network || !network->IsInitialized() ) {
            MKT_CORE_LOGGER_ERROR( "Assistant: the MCP server needs the network service." );
            return false;
        }

        // The transport outlives Stop: connections already accepted still reach it.
        if ( !mTransport ) {
            mTransport = eastl::make_unique<HttpTransport>( *this, *network );
        }

        if ( mTransport->IsListening() ) {
            return true;
        }

        if ( !mTransport->Listen( mOptions.mPort ) ) {
            MKT_CORE_LOGGER_ERROR( "Assistant: the MCP server cannot listen on {}:{}; is the port in use?", kLoopbackAddress, mOptions.mPort );
            return false;
        }

        MKT_CORE_LOGGER_INFO( "Assistant: MCP server listening at {}", GetEndpoint() );
        return true;
#else
        MKT_CORE_LOGGER_ERROR( "Assistant: the MCP server needs the Networking module." );
        return false;
#endif
    }

    auto McpServer::Stop() -> void {
        if ( mTransport ) {
            mTransport->Stop();
        }

        RejectAll( "The editor stopped its MCP server." );
    }

    auto McpServer::IsRunning() const -> bool {
        return mTransport && mTransport->IsListening();
    }

    auto McpServer::SetOptions( const ServerOptions& options ) -> void {
        const auto port{ mOptions.mPort };
        mOptions = options;

        // The port changes on the next Start.
        mOptions.mPort = IsRunning() ? port : options.mPort;
    }

    auto McpServer::SetProjectAccess( std::string token, const eastl::span<const std::string> approved ) -> void {
        mProjectToken = std::move( token );
        mApproved.assign( approved.begin(), approved.end() );

        for ( auto& client: mClients ) {
            if ( client.mTrust == ClientTrust::eApproved ) {
                client.mTrust = ClientTrust::ePending;
            }

            if ( client.mTrust == ClientTrust::ePending && eastl::find( mApproved.begin(), mApproved.end(), client.mName ) != mApproved.end() ) {
                client.mTrust = ClientTrust::eApproved;
            }
        }
    }

    auto McpServer::SetAccessCallback( AccessCallback callback ) -> void {
        mOnAccessChanged = std::move( callback );
    }

    auto McpServer::GetEndpoint() const -> std::string {
        return fmt::format( "http://{}:{}{}", kLoopbackAddress, mOptions.mPort, kEndpointPath );
    }

    auto McpServer::Enqueue( Exchange exchange ) -> void {
        {
            const std::scoped_lock lock{ mQueueMutex };

            if ( mQueue.size() < kMaxQueuedRequests ) {
                mQueue.push_back( std::move( exchange ) );
                return;
            }
        }

        exchange.mRespond( MakeErrorReply( kStatusUnavailable, ErrorCode::eInternalError, "The editor is busy; retry later." ) );
    }

    auto McpServer::Update() -> void {
        if ( mActiveCall ) {
            if ( mActiveCall->GetElapsed() > kCallTimeout ) {
                mActiveCall->Finish( ToolResult::Error( "The call took too long and was abandoned." ) );
            }

            try {
                mActiveCall->Poll();
            } catch ( const std::exception& error ) {
                mActiveCall->Finish( ToolResult::Error( error.what() ) );
            }

            FinishActiveCall();
        }

        while ( !mActiveCall && !mWaiting.empty() ) {
            auto request{ std::move( mWaiting.front() ) };
            mWaiting.pop_front();
            CallTool( std::move( request ) );
        }

        eastl::deque<Exchange> incoming{};
        {
            const std::scoped_lock lock{ mQueueMutex };
            incoming.swap( mQueue );
        }

        for ( auto& exchange: incoming ) {
            Process( std::move( exchange ) );
        }

        ExpireApprovals();
    }

    auto McpServer::Process( Exchange exchange ) -> void {
        Request request{ .mExchange = std::move( exchange ) };

        if ( !IsOriginAllowed( request.mExchange ) ) {
            RespondError( request, kStatusForbidden, ErrorCode::eInvalidRequest, "Requests from web pages are not allowed." );
            return;
        }

        try {
            request.mMessage = nlohmann::json::parse( request.mExchange.mBody );
        } catch ( const nlohmann::json::parse_error& ) {
            RespondError( request, kStatusBadRequest, ErrorCode::eParseError, "The body is not JSON." );
            return;
        }

        const auto& message{ request.mMessage };

        if ( !message.is_object() || GetMember<std::string>( message, "jsonrpc", {} ) != "2.0" || !message.contains( "method" ) ) {
            RespondError( request, kStatusBadRequest, ErrorCode::eInvalidRequest, "Expected one JSON-RPC 2.0 request." );
            return;
        }

        request.mMethod = GetMember<std::string>( message, "method", {} );

        // Notifications ( initialized, cancelled ) need no answer.
        if ( !message.contains( "id" ) ) {
            request.mExchange.mRespond( Reply{ .mStatus = kStatusAccepted, .mContentType = {} } );
            return;
        }

        request.mId = message["id"];

        bool trusted{};

        if ( !Authorize( request.mExchange, trusted ) ) {
            RespondError( request, kStatusUnauthorized, ErrorCode::eInvalidRequest,
                "Missing or wrong bearer token. Each project has its own: open this project in the editor, or write its client configuration again ( Assistant › Connect a client )." );
            return;
        }

        const nlohmann::json params = GetMember<nlohmann::json>( message, "params", nlohmann::json::object() );
        const nlohmann::json meta = GetMember<nlohmann::json>( params, "_meta", nlohmann::json::object() );
        const auto version{ GetMember<std::string>( meta, kMetaProtocolVersion, {} ) };
        std::string clientVersion{};
        request.mModern = !version.empty();

        if ( request.mModern ) {
            if ( version != kModernVersion ) {
                nlohmann::json supported = nlohmann::json::array( { kModernVersion } );
                RespondError( request, kStatusBadRequest, ErrorCode::eUnsupportedProtocolVersion, "Unsupported protocol version",
                    { { "supported", std::move( supported ) }, { "requested", version } } );
                return;
            }

            if ( const auto mismatch{ CheckModernHeaders( request ) } ) {
                RespondError( request, kStatusBadRequest, ErrorCode::eHeaderMismatch, *mismatch );
                return;
            }

            const auto info = GetMember<nlohmann::json>( meta, kMetaClientInfo, nlohmann::json::object() );
            request.mClient = GetMember<std::string>( info, "name", std::string{ kUnknownClient } );
            clientVersion = GetMember<std::string>( info, "version", {} );
        }
        else if ( request.mMethod == "initialize" ) {
            const auto info = GetMember<nlohmann::json>( params, "clientInfo", nlohmann::json::object() );
            request.mClient = GetMember<std::string>( info, "name", std::string{ kUnknownClient } );
            clientVersion = GetMember<std::string>( info, "version", {} );
        }
        else if ( const auto session{ request.mExchange.GetHeader( "mcp-session-id" ) } ) {
            const auto known{ mLegacySessions.find( *session ) };

            // 2025 clients start a new session when theirs is unknown, after an editor restart for one.
            if ( known == mLegacySessions.end() ) {
                RespondError( request, kStatusNotFound, ErrorCode::eInvalidRequest, "Unknown session; initialize again." );
                return;
            }

            request.mClient = known->second;
        }
        else {
            request.mClient = kUnknownClient;
        }

        const auto& client{ TouchClient( request.mClient, clientVersion, trusted ) };
        const bool handshake{ request.mMethod == "server/discover" || request.mMethod == "initialize" || request.mMethod == "ping" };

        if ( !handshake && client.mTrust == ClientTrust::eDenied ) {
            RespondError( request, kStatusForbidden, ErrorCode::eInvalidRequest, "The user denied this client in the editor." );
            return;
        }

        // Held, not refused: the editor asks the user, and the answer releases the request.
        if ( !handshake && client.mTrust == ClientTrust::ePending ) {
            mAwaitingApproval.emplace_back( std::move( request ), std::chrono::steady_clock::now() );
            return;
        }

        Dispatch( std::move( request ) );
    }

    auto McpServer::Dispatch( Request request ) -> void {
        const auto& method{ request.mMethod };
        const nlohmann::json params = GetMember<nlohmann::json>( request.mMessage, "params", nlohmann::json::object() );

        if ( method == "server/discover" ) {
            Respond( request, MakeDiscoverResult() );
        }
        else if ( method == "initialize" ) {
            auto session{ MakeRandomToken() };
            mLegacySessions[session] = request.mClient;
            Respond( request, MakeInitializeResult( params ), std::move( session ) );
        }
        else if ( method == "ping" ) {
            Respond( request, nlohmann::json::object() );
        }
        else if ( method == "tools/list" ) {
            Respond( request, ListTools() );
        }
        else if ( method == "tools/call" ) {
            CallTool( std::move( request ) );
        }
        else if ( method == "resources/list" ) {
            Respond( request, ListResources() );
        }
        else if ( method == "resources/templates/list" ) {
            Respond( request, { { "resourceTemplates", nlohmann::json::array() } } );
        }
        else if ( method == "resources/read" ) {
            ReadResource( request );
        }
        else {
            // The modern revision tells an unknown method apart from a missing endpoint by status.
            RespondError( request, request.mModern ? kStatusNotFound : kStatusOk, ErrorCode::eMethodNotFound, "Method not found" );
        }
    }

    auto McpServer::SearchTools( const std::string_view name, const nlohmann::json& arguments ) const -> ToolResult {
        const auto available{ [this]( const Tool& tool ) { return Catalog::IsAvailable( tool, mOptions.mFilter ); } };

        if ( name == kListToolGroups ) {
            nlohmann::json groups = nlohmann::json::object();

            for ( const auto& tool: mCatalog.GetTools() ) {
                if ( available( tool ) ) {
                    groups[tool.mGroup].push_back( tool.mName );
                }
            }

            return ToolResult::Json( std::move( groups ) );
        }

        const auto group{ GetMember<std::string>( arguments, "group", {} ) };
        const auto names = GetMember<nlohmann::json>( arguments, "names", nlohmann::json::array() );
        nlohmann::json tools = nlohmann::json::array();

        for ( const auto& tool: mCatalog.GetTools() ) {
            bool named{};

            for ( const auto& entry: names ) {
                named |= entry.is_string() && entry.get<std::string>() == tool.mName;
            }

            if ( available( tool ) && ( named || ( !group.empty() && tool.mGroup == group ) ) ) {
                tools.push_back( Catalog::Describe( tool ) );
            }
        }

        return ToolResult::Json( std::move( tools ) );
    }

    auto McpServer::CallTool( Request request ) -> void {
        const nlohmann::json params = GetMember<nlohmann::json>( request.mMessage, "params", nlohmann::json::object() );
        auto name{ GetMember<std::string>( params, "name", {} ) };
        auto arguments = GetMember<nlohmann::json>( params, "arguments", nlohmann::json::object() );

        if ( name == kListToolGroups || name == kDescribeTools ) {
            Respond( request, SearchTools( name, arguments ).ToJson() );
            return;
        }

        // A call through the search runs the named tool, with the same checks as a direct call.
        if ( name == kCallTool ) {
            name = GetMember<std::string>( arguments, "name", {} );
            arguments = GetMember<nlohmann::json>( arguments, "arguments", nlohmann::json::object() );
        }

        const auto* tool{ mCatalog.FindTool( name ) };

        if ( !tool || !Catalog::IsAvailable( *tool, mOptions.mFilter ) ) {
            RespondError( request, kStatusOk, ErrorCode::eInvalidParams, fmt::format( "Unknown tool: {}", name ) );
            return;
        }

        // One call at a time: the next starts when this one finishes.
        if ( mActiveCall ) {
            mWaiting.push_back( std::move( request ) );
            return;
        }

        if ( auto* client{ FindClient( request.mClient ) } ) {
            ++client->mCalls;
        }

        MKT_CORE_LOGGER_INFO( "Assistant: {} called {}", request.mClient, name );

        mActiveCall = eastl::make_unique<ToolCall>( name, std::move( arguments ), request.mClient );
        mActiveRequest = std::move( request );

        try {
            tool->mHandler( *mActiveCall );
        } catch ( const std::exception& error ) {
            mActiveCall->Finish( ToolResult::Error( error.what() ) );
        }

        FinishActiveCall();
    }

    auto McpServer::FinishActiveCall() -> void {
        if ( !mActiveCall || !mActiveCall->IsFinished() ) {
            return;
        }

        auto result{ mActiveCall->TakeResult() };
        Respond( *mActiveRequest, result.ToJson() );
        mActiveCall.reset();
        mActiveRequest.reset();
    }

    auto McpServer::ReadResource( Request& request ) -> void {
        const nlohmann::json params = GetMember<nlohmann::json>( request.mMessage, "params", nlohmann::json::object() );
        const auto uri{ GetMember<std::string>( params, "uri", {} ) };
        const auto resource{ mCatalog.GetResource( uri ) };
        const auto text{ resource && resource->mRead ? resource->mRead() : eastl::nullopt };

        if ( !text ) {
            RespondError( request, kStatusOk, ErrorCode::eInvalidParams, fmt::format( "Resource not found: {}", uri ), { { "uri", uri } } );
            return;
        }

        nlohmann::json contents = nlohmann::json::array();
        contents.push_back( { { "uri", uri }, { "mimeType", resource->mMimeType }, { "text", *text } } );
        Respond( request, { { "contents", std::move( contents ) }, { "ttlMs", kListCacheMilliseconds }, { "cacheScope", "private" } } );
    }

    auto McpServer::ListTools() const -> nlohmann::json {
        nlohmann::json tools = nlohmann::json::array();

        // The search tools filter what they reach, so read-only mode keeps them.
        if ( mOptions.mToolSearch ) {
            for ( const auto& tool: mSearchTools ) {
                tools.push_back( Catalog::Describe( tool ) );
            }
        }
        else {
            for ( const auto& tool: mCatalog.GetTools() ) {
                if ( Catalog::IsAvailable( tool, mOptions.mFilter ) ) {
                    tools.push_back( Catalog::Describe( tool ) );
                }
            }
        }

        return { { "tools", std::move( tools ) }, { "ttlMs", kListCacheMilliseconds }, { "cacheScope", "private" } };
    }

    auto McpServer::ListResources() const -> nlohmann::json {
        nlohmann::json resources = nlohmann::json::array();

        for ( const auto& resource: mCatalog.ListResources() ) {
            resources.push_back( {
                { "uri", resource.mUri },
                { "name", resource.mName },
                { "title", resource.mTitle },
                { "description", resource.mDescription },
                { "mimeType", resource.mMimeType },
            } );
        }

        return { { "resources", std::move( resources ) }, { "ttlMs", kListCacheMilliseconds }, { "cacheScope", "private" } };
    }

    static auto MakeCapabilities() -> nlohmann::json {
        return {
            { "tools", { { "listChanged", false } } },
            { "resources", { { "listChanged", false }, { "subscribe", false } } },
        };
    }

    auto McpServer::MakeDiscoverResult() const -> nlohmann::json {
        nlohmann::json versions = nlohmann::json::array( { kModernVersion } );
        return {
            { "supportedVersions", std::move( versions ) },
            { "capabilities", MakeCapabilities() },
            { "instructions", mOptions.mInstructions },
            { "ttlMs", kDiscoverCacheMilliseconds },
            { "cacheScope", "private" },
        };
    }

    auto McpServer::MakeInitializeResult( const nlohmann::json& params ) const -> nlohmann::json {
        const auto requested{ GetMember<std::string>( params, "protocolVersion", {} ) };
        const bool known{ std::ranges::find( kLegacyVersions, std::string_view{ requested } ) != kLegacyVersions.end() };

        return {
            { "protocolVersion", known ? std::string_view{ requested } : kLegacyVersions.front() },
            { "capabilities", MakeCapabilities() },
            { "serverInfo", { { "name", kServerName }, { "title", kServerTitle }, { "version", kServerVersion } } },
            { "instructions", mOptions.mInstructions },
        };
    }

    auto McpServer::Respond( Request& request, nlohmann::json result, std::string sessionId ) -> void {
        if ( request.mModern ) {
            result["resultType"] = "complete";
            result["_meta"][std::string{ kMetaServerInfo }] = { { "name", kServerName }, { "version", kServerVersion } };
        }

        request.mExchange.mRespond( Reply{ .mStatus = kStatusOk, .mBody = MakeResult( request.mId, std::move( result ) ).dump(), .mSessionId = std::move( sessionId ) } );
    }

    auto McpServer::RespondError( Request& request, const core::u32 status, const ErrorCode code, const std::string_view message, nlohmann::json data ) -> void {
        request.mExchange.mRespond( Reply{ .mStatus = status, .mBody = MakeError( request.mId, code, message, std::move( data ) ).dump() } );
    }

    auto McpServer::CheckModernHeaders( const Request& request ) const -> eastl::optional<std::string> {
        const auto& exchange{ request.mExchange };
        const auto version{ exchange.GetHeader( "mcp-protocol-version" ) };
        const auto method{ exchange.GetHeader( "mcp-method" ) };

        if ( !version || *version != kModernVersion ) {
            return std::string{ "The MCP-Protocol-Version header is missing or differs from _meta." };
        }

        if ( !method || *method != request.mMethod ) {
            return std::string{ "The Mcp-Method header is missing or differs from the body." };
        }

        // Calls and reads also name their target in a header.
        const std::string_view key{ request.mMethod == "tools/call" ? "name" : request.mMethod == "resources/read" ? "uri" : "" };

        if ( key.empty() ) {
            return eastl::nullopt;
        }

        const nlohmann::json params = GetMember<nlohmann::json>( request.mMessage, "params", nlohmann::json::object() );
        const auto name{ exchange.GetHeader( "mcp-name" ) };

        if ( !name || DecodeHeaderValue( *name ) != GetMember<std::string>( params, key, {} ) ) {
            return std::string{ "The Mcp-Name header is missing or differs from the body." };
        }

        return eastl::nullopt;
    }

    auto McpServer::Authorize( const Exchange& exchange, bool& trusted ) const -> bool {
        const auto header{ exchange.GetHeader( "authorization" ) };

        if ( !header || header->size() <= kBearerPrefix.size() || ToLower( header->substr( 0, kBearerPrefix.size() ) ) != kBearerPrefix ) {
            return false;
        }

        const auto token{ header->substr( kBearerPrefix.size() ) };
        trusted = token == mSessionToken;
        return trusted || ( !mProjectToken.empty() && token == mProjectToken );
    }

    auto McpServer::IsOriginAllowed( const Exchange& exchange ) const -> bool {
        // Agents are programs and send no Origin; browsers always do. Only pages on this machine pass.
        const auto origin{ exchange.GetHeader( "origin" ) };

        if ( !origin ) {
            return true;
        }

        const auto scheme{ origin->find( kSchemeSeparator ) };

        if ( scheme == std::string::npos ) {
            return false;
        }

        const auto start{ scheme + kSchemeSeparator.size() };
        const bool bracketed{ origin->compare( start, 1, "[" ) == 0 };
        const auto end{ bracketed ? origin->find( ']', start ) + 1 : origin->find_first_of( ":/", start ) };
        const auto host{ ToLower( origin->substr( start, end == std::string::npos ? std::string::npos : end - start ) ) };
        return std::ranges::find( kLoopbackHosts, std::string_view{ host } ) != kLoopbackHosts.end();
    }

    auto McpServer::TouchClient( const std::string_view name, const std::string_view version, const bool trusted ) -> ClientRecord& {
        auto* client{ FindClient( name ) };

        if ( !client ) {
            const bool approved{ eastl::find( mApproved.begin(), mApproved.end(), std::string{ name } ) != mApproved.end() };
            mClients.push_back( ClientRecord{ .mName = std::string{ name }, .mTrust = approved ? ClientTrust::eApproved : ClientTrust::ePending } );
            client = &mClients.back();
        }

        if ( trusted ) {
            client->mTrust = ClientTrust::eTrusted;
        }

        if ( !version.empty() ) {
            client->mVersion = version;
        }

        client->mLastSeen = std::chrono::system_clock::now();
        return *client;
    }

    auto McpServer::FindClient( const std::string_view name ) -> ClientRecord* {
        const auto client{ eastl::find_if( mClients.begin(), mClients.end(), [name]( const ClientRecord& entry ) { return entry.mName == name; } ) };
        return client == mClients.end() ? nullptr : client;
    }

    auto McpServer::GetPendingClient() const -> const ClientRecord* {
        const auto client{ eastl::find_if( mClients.begin(), mClients.end(), []( const ClientRecord& entry ) { return entry.mTrust == ClientTrust::ePending; } ) };
        return client == mClients.end() ? nullptr : client;
    }

    auto McpServer::ResolveClient( const std::string_view name, const bool approve ) -> void {
        auto* client{ FindClient( name ) };

        if ( !client || client->mTrust != ClientTrust::ePending ) {
            return;
        }

        client->mTrust = approve ? ClientTrust::eApproved : ClientTrust::eDenied;

        if ( approve ) {
            mApproved.emplace_back( name );

            if ( mOnAccessChanged ) {
                mOnAccessChanged( mApproved );
            }
        }

        ReleaseApprovals( name, approve );
    }

    auto McpServer::ForgetClient( const std::string_view name ) -> void {
        const auto approved{ eastl::find( mApproved.begin(), mApproved.end(), std::string{ name } ) };

        if ( approved != mApproved.end() ) {
            mApproved.erase( approved );

            if ( mOnAccessChanged ) {
                mOnAccessChanged( mApproved );
            }
        }

        if ( auto* client{ FindClient( name ) }; client && client->mTrust != ClientTrust::eTrusted ) {
            client->mTrust = ClientTrust::eDenied;
        }
    }

    auto McpServer::ReleaseApprovals( const std::string_view client, const bool approved ) -> void {
        eastl::vector<Request> released{};

        for ( auto entry{ mAwaitingApproval.begin() }; entry != mAwaitingApproval.end(); ) {
            if ( entry->first.mClient == client ) {
                released.push_back( std::move( entry->first ) );
                entry = mAwaitingApproval.erase( entry );
            }
            else {
                ++entry;
            }
        }

        for ( auto& request: released ) {
            if ( approved ) {
                Dispatch( std::move( request ) );
            }
            else {
                RespondError( request, kStatusForbidden, ErrorCode::eInvalidRequest, "The user denied this client in the editor." );
            }
        }
    }

    auto McpServer::ExpireApprovals() -> void {
        const auto now{ std::chrono::steady_clock::now() };

        for ( auto entry{ mAwaitingApproval.begin() }; entry != mAwaitingApproval.end(); ) {
            if ( now - entry->second > kApprovalTimeout ) {
                RespondError( entry->first, kStatusForbidden, ErrorCode::eInvalidRequest, "Waiting for the user to approve this client in the editor; retry once approved." );
                entry = mAwaitingApproval.erase( entry );
            }
            else {
                ++entry;
            }
        }
    }

    auto McpServer::RejectAll( const std::string_view message ) -> void {
        if ( mActiveCall ) {
            mActiveCall->Finish( ToolResult::Error( message ) );
            FinishActiveCall();
        }

        for ( auto& request: mWaiting ) {
            RespondError( request, kStatusUnavailable, ErrorCode::eInternalError, message );
        }

        for ( auto& [request, since]: mAwaitingApproval ) {
            RespondError( request, kStatusUnavailable, ErrorCode::eInternalError, message );
        }

        mWaiting.clear();
        mAwaitingApproval.clear();

        eastl::deque<Exchange> queued{};
        {
            const std::scoped_lock lock{ mQueueMutex };
            queued.swap( mQueue );
        }

        for ( auto& exchange: queued ) {
            exchange.mRespond( MakeErrorReply( kStatusUnavailable, ErrorCode::eInternalError, message ) );
        }
    }
}// namespace mikoto::editor::mcp
