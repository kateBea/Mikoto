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


#ifndef MIKOTO_MCP_ACP_CLIENT_HH
#define MIKOTO_MCP_ACP_CLIENT_HH

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <nlohmann/json.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

struct SDL_Process;

// Agent Client Protocol: the editor hosts a coding agent as a child process and talks to it
// with JSON-RPC over its standard input and output, one message a line.
// https://agentclientprotocol.com/protocol/overview
namespace mikoto::editor::acp {

    inline constexpr core::i32 kProtocolVersion{ 1 };

    /** What the assistant is doing. */
    enum class AgentState : core::u8 {
        eStopped,
        eStarting, /**< /< The process runs; initialize and session/new are on their way. */
        eReady,   /**< /< A session is open and waits for a prompt. */
        eWorking, /**< /< A prompt turn runs. */
        eFailed,  /**< /< The process could not start, exited or refused the session. */
    };

    /** One block of the conversation as the panel shows it. */
    struct ChatEntry {
        /** Who or what an entry is from. */
        enum class Kind : core::u8 {
            eUser,
            eAgent,
            eThought,
            eTool,
            ePlan,
            eNotice,
            eError,
        };

        Kind mKind{ Kind::eNotice };
        std::string mText{};

        /** Tool calls: the agent's id, its kind ( read, edit, execute… ), status and input. */
        std::string mToolId{};
        std::string mToolKind{};
        std::string mStatus{};
        std::string mDetail{};
        std::string mInput{}; /**< The values a tool was called with, on one line. */

        /** When it began, in seconds since 1970; 0 in chats from before it was kept. */
        core::i64 mTime{};

        /** Message chunks with the same id extend one entry. */
        std::string mMessageId{};
    };

    /** An answer the user can give when the assistant asks for permission. */
    struct PermissionOption {
        std::string mId{};
        std::string mName{};
        std::string mKind{};
    };

    /** The agent asks before a tool call: the user picks one of its options. */
    struct PermissionRequest {
        nlohmann::json mRequestId{};
        std::string mTitle{};
        std::string mDetail{};
        eastl::vector<PermissionOption> mOptions{};
    };

    /** A picture that goes to the agent with a message. */
    struct Picture {
        std::string mData{}; /**< Base64. */
        std::string mMimeType{ "image/png" };
    };

    /** Something the agent lets the user choose for the session, such as its model or what it may do without asking. */
    struct SessionOption {
        /** The request that changes it: agents from before configuration options only have modes. */
        enum class Source : core::u8 {
            eOption,
            eMode,
        };

        struct Choice {
            std::string mValue{};
            std::string mName{};
            std::string mHelp{};
        };

        std::string mId{};
        std::string mName{};
        std::string mHelp{};
        std::string mValue{};
        eastl::vector<Choice> mChoices{};
        Source mSource{ Source::eOption };
    };

    /** How to start an agent and where it works. */
    struct AgentLaunch {
        /** A command line run through the system shell ( "npx -y @agentclientprotocol/claude-agent-acp" ). */
        std::string mCommand{};
        std::filesystem::path mFolder{};

        /** The MCP servers handed to the session: the editor's, when the agent speaks HTTP. */
        nlohmann::json mHttpServers = nlohmann::json::array();
    };

    /** One hosted agent: its process, its session and the conversation so far.
     *
     * Everything runs on the main thread: Update reads what the agent wrote ( the pipes do not
     * block ) and answers its requests.
     */
    class AcpClient final {
    public:
        AcpClient() = default;

        AcpClient( const AcpClient& ) = delete;

        auto operator=( const AcpClient& ) -> AcpClient& = delete;

        auto Stop() -> void;

        /** Reads the agent's messages, sends what waits, and notices the process exiting. */
        auto Update() -> void;

        /** Asks the agent to end the turn; pending permission requests are cancelled. */
        auto Cancel() -> void;

        /** Answers the oldest permission request with one of its options. */
        auto AnswerPermission( std::string_view optionId ) -> void;

        /** Replaces the conversation, for a chat loaded from disk. */
        auto SetEntries( eastl::vector<ChatEntry> entries ) -> void;

        MKT_NODISCARD auto Start( const AgentLaunch& launch ) -> bool;

        /** Sends a prompt; false unless a session waits for one. */
        MKT_NODISCARD auto Prompt( std::string_view text, eastl::span<const Picture> pictures = {} ) -> bool;

        /** Chooses for the session. The agent answers with what holds from then on. */
        auto SetOption( std::string_view id, std::string_view value ) -> void;

        /** Empty until a session is open, and for agents that offer nothing. */
        MKT_NODISCARD auto GetOptions() const -> eastl::span<const SessionOption> { return mOptions; }
        MKT_NODISCARD auto CanSeePictures() const -> bool { return mCanSeePictures; }

        MKT_NODISCARD auto GetState() const -> AgentState { return mState; }
        MKT_NODISCARD auto GetPermission() const -> const PermissionRequest*;
        MKT_NODISCARD auto GetAgentTitle() const -> const std::string& { return mAgentTitle; }
        MKT_NODISCARD auto GetEntries() const -> eastl::span<const ChatEntry> { return mEntries; }

        ~AcpClient();

    private:
        // [Internal types]
        using ResponseHandler = std::function<void( const nlohmann::json& result, const nlohmann::json& error )>;

    private:
        // [Internal usage]
        auto Send( nlohmann::json message ) -> void;
        auto Respond( const nlohmann::json& id, nlohmann::json result ) -> void;
        auto Request( std::string_view method, nlohmann::json params, ResponseHandler handler ) -> void;
        auto RespondError( const nlohmann::json& id, core::i32 code, std::string_view message ) -> void;

        auto FlushInput() -> void;
        auto ReadPipe( bool errors ) -> void;
        auto HandleLine( std::string_view line ) -> void;
        auto KeepErrorLine( eastl::string_view line ) -> void;
        auto HandleUpdate( const nlohmann::json& update ) -> void;
        auto HandleAgentRequest( const nlohmann::json& message ) -> void;

        auto ReadOptions( const nlohmann::json& options ) -> void;
        auto ReadModes( const nlohmann::json& modes ) -> void;

        auto Fail( std::string message ) -> void;
        auto OpenSession( const nlohmann::json& capabilities ) -> void;
        auto AddEntry( ChatEntry::Kind kind, std::string text ) -> void;
        auto AppendChunk( ChatEntry::Kind kind, const nlohmann::json& update ) -> void;

    private:
        SDL_Process* mProcess{};
        AgentState mState{ AgentState::eStopped };
        AgentLaunch mLaunch{};

        std::string mSessionId{};
        std::string mAgentTitle{};
        eastl::vector<SessionOption> mOptions{};
        bool mCanSeePictures{};

        std::string mOutput{};
        std::string mErrors{};

        // The agent's last stderr lines: shown in the chat when it exits.
        eastl::vector<eastl::string> mErrorTail{};
        std::string mInput{};

        core::i64 mNextId{ 1 };
        ankerl::unordered_dense::map<core::i64, ResponseHandler> mPending{};

        eastl::vector<ChatEntry> mEntries{};
        eastl::vector<PermissionRequest> mPermissions{};
    };
}// namespace mikoto::editor::acp

#endif// MIKOTO_MCP_ACP_CLIENT_HH
