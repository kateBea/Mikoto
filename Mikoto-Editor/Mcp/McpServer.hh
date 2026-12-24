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


#ifndef MIKOTO_MCP_MCP_SERVER_HH
#define MIKOTO_MCP_MCP_SERVER_HH

#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>

#include <EASTL/deque.h>
#include <EASTL/optional.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <nlohmann/json.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Mcp/McpCatalog.hh>
#include <Mcp/McpSettings.hh>

namespace mikoto::editor::mcp {

    inline constexpr std::string_view kLoopbackAddress{ "127.0.0.1" };
    inline constexpr std::string_view kEndpointPath{ "/mcp" };

    /** An HTTP status, content type and body; what the transport writes back. */
    struct Reply {
        core::u32 mStatus{ 200 };
        std::string mBody{};
        std::string mContentType{ "application/json" };
        std::string mSessionId{};
    };

    /** One HTTP request to the MCP endpoint, waiting for the main thread to answer it. */
    struct Exchange {
        std::string mMethod{};
        std::string mBody{};

        /** Header names in lower case. */
        ankerl::unordered_dense::map<std::string, std::string> mHeaders{};

        /** Writes the reply; safe to call from the main thread, once. */
        std::function<void( Reply )> mRespond{};

        MKT_NODISCARD auto GetHeader( std::string_view name ) const -> eastl::optional<std::string>;
    };

    /** How the server listens and what it offers. */
    struct ServerOptions {
        core::u16 mPort{ kDefaultPort };
        CatalogFilter mFilter{};
        std::string mInstructions{};

        /**
         * tools/list offers only the tool search ( list_tool_groups, describe_tools, call_tool ),
         * so a large catalogue does not fill the agent's context.
         */
        bool mToolSearch{};
    };

    /** Whether a client may use the tools. */
    enum class ClientTrust : core::u8 {
        eTrusted, /**< /< Started by the Assistant panel, which holds the session token. */
        eApproved, /**< /< Approved in the editor once; remembered by the project. */
        ePending, /**< /< Waiting for the user to approve or deny it. */
        eDenied,  /**< /< Denied until the editor closes. */
    };

    /** An assistant that connected, and whether the user allowed it. */
    struct ClientRecord {
        std::string mName{};
        std::string mVersion{};
        ClientTrust mTrust{ ClientTrust::ePending };
        core::u32 mCalls{};
        std::chrono::system_clock::time_point mLastSeen{};
    };

    /** Saves the project's approved clients; called whenever the list changes. */
    using AccessCallback = std::function<void( eastl::span<const std::string> approved )>;

    class HttpTransport;

    /** The editor's MCP server.
     *
     * Streamable HTTP on loopback. The transport thread only queues requests: every
     * request is checked and answered on the main thread in Update, and tool calls run
     * one at a time, so tools may use the editor like any panel does.
     *
     * Serves the stateless 2026-07-28 revision and the initialize handshake of the
     * 2025 revisions. Requests need a bearer token: the project token ( written into
     * client configurations; each new client is approved once in the editor ) or the
     * session token the Assistant panel hands to the agents it starts.
     */
    class McpServer final {
    public:
        explicit McpServer( Catalog& catalog );

        McpServer( const McpServer& ) = delete;

        auto operator=( const McpServer& ) -> McpServer& = delete;

        auto Stop() -> void;

        /** Applies settings that do not need a restart ( filter, instructions ). */
        auto SetOptions( const ServerOptions& options ) -> void;

        /**
         * Sets the project's token and the clients it approved.
         * @param token Bearer token written into the project's client configurations.
         * @param approved Client names approved before.
         */
        auto SetProjectAccess( std::string token, eastl::span<const std::string> approved ) -> void;
        auto SetAccessCallback( AccessCallback callback ) -> void;

        /** Answers queued requests and advances the running tool call. Main thread. */
        auto Update() -> void;

        auto ResolveClient( std::string_view name, bool approve ) -> void;

        /** Removes a client's approval; it is asked again on its next request. */
        auto ForgetClient( std::string_view name ) -> void;

        /** Queues a request; called by the transport thread. */
        auto Enqueue( Exchange exchange ) -> void;

        /**
         * Starts listening on loopback.
         * @returns False when networking is not built in or the port is taken.
         */
        MKT_NODISCARD auto Start( const ServerOptions& options ) -> bool;
        MKT_NODISCARD auto IsRunning() const -> bool;

        MKT_NODISCARD auto GetOptions() const -> const ServerOptions& { return mOptions; }

        MKT_NODISCARD auto GetEndpoint() const -> std::string;
        MKT_NODISCARD auto GetSessionToken() const -> const std::string& { return mSessionToken; }

        MKT_NODISCARD auto GetClients() const -> eastl::span<const ClientRecord> { return mClients; }

        /** The first client waiting for approval, if any. */
        MKT_NODISCARD auto GetPendingClient() const -> const ClientRecord*;

        ~McpServer();

    private:
        // [Internal types]
        struct Request {
            nlohmann::json mMessage{};
            nlohmann::json mId{};
            std::string mMethod{};
            std::string mClient{};
            bool mModern{};
            Exchange mExchange{};
        };

    private:
        // [Internal usage]
        auto ExpireApprovals() -> void;
        auto FinishActiveCall() -> void;
        auto Dispatch( Request request ) -> void;
        auto Process( Exchange exchange ) -> void;
        auto RejectAll( std::string_view message ) -> void;
        auto ReleaseApprovals( std::string_view client, bool approved ) -> void;

        auto Respond( Request& request, nlohmann::json result, std::string sessionId = {} ) -> void;
        auto RespondError( Request& request, core::u32 status, ErrorCode code, std::string_view message, nlohmann::json data = nullptr ) -> void;

        auto CallTool( Request request ) -> void;
        auto ReadResource( Request& request ) -> void;

        auto TouchClient( std::string_view name, std::string_view version, bool trusted ) -> ClientRecord&;

        MKT_NODISCARD auto IsOriginAllowed( const Exchange& exchange ) const -> bool;
        MKT_NODISCARD auto Authorize( const Exchange& exchange, bool& trusted ) const -> bool;
        MKT_NODISCARD auto CheckModernHeaders( const Request& request ) const -> eastl::optional<std::string>;

        MKT_NODISCARD auto ListTools() const -> nlohmann::json;
        MKT_NODISCARD auto ListResources() const -> nlohmann::json;
        MKT_NODISCARD auto MakeDiscoverResult() const -> nlohmann::json;
        MKT_NODISCARD auto MakeInitializeResult( const nlohmann::json& params ) const -> nlohmann::json;
        MKT_NODISCARD auto SearchTools( std::string_view name, const nlohmann::json& arguments ) const -> ToolResult;

        MKT_NODISCARD auto FindClient( std::string_view name ) -> ClientRecord*;

    private:
        Catalog& mCatalog;
        ServerOptions mOptions{};

        // The tool search: described here, answered by the server itself.
        eastl::vector<Tool> mSearchTools{};

        eastl::unique_ptr<HttpTransport> mTransport{};

        std::mutex mQueueMutex{};
        eastl::deque<Exchange> mQueue{};

        // The tool call in progress and the requests that arrived while it runs.
        eastl::optional<Request> mActiveRequest{};
        eastl::unique_ptr<ToolCall> mActiveCall{};
        eastl::deque<Request> mWaiting{};

        // Requests held until the user approves their client.
        eastl::vector<eastl::pair<Request, std::chrono::steady_clock::time_point>> mAwaitingApproval{};

        std::string mProjectToken{};
        std::string mSessionToken{};
        eastl::vector<std::string> mApproved{};
        eastl::vector<ClientRecord> mClients{};
        AccessCallback mOnAccessChanged{};

        // Legacy sessions minted by initialize: session id to client name.
        ankerl::unordered_dense::map<std::string, std::string> mLegacySessions{};
    };
}// namespace mikoto::editor::mcp

#endif// MIKOTO_MCP_MCP_SERVER_HH
