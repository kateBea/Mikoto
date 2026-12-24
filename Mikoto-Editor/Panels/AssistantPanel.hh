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


#ifndef MIKOTO_PANELS_ASSISTANT_PANEL_HH
#define MIKOTO_PANELS_ASSISTANT_PANEL_HH

#include <filesystem>
#include <string>

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Mcp/AcpClient.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;
    class EditorMcp;

    /** The coding agents the panel hosts through the Agent Client Protocol. */
    enum class AssistantAgent : core::u8 {
        eClaudeCode,
        eCodex,
        eGemini,
        eOpenCode,
        eCursor,
        eCustom,
        COUNT,
    };

    /** What the Assistant panel is made with. */
    struct AssistantPanelCreateInfo {
        EditorState* mState{};
        EditorMcp* mMcp{};

        eastl::string mGroup{ "Tools" };
        bool mIsToggleable{ true };
    };

    /** Chats with a coding agent that works on the project through the editor's MCP tools.
     *
     * The panel starts the chosen agent ( Claude Code, Codex, … ) as a child process, opens a
     * session in the project folder with the editor's MCP server, and shows the conversation:
     * the agent's messages, its tool calls and its permission requests. Chats are kept in the
     * project's .mikoto/Chats folder. The Connect view writes the configurations agents run in
     * a terminal need, and lists the clients connected to the server.
     */
    class AssistantPanel final : public Panel {
    public:
        static constexpr core::usize kPromptCapacity{ 4096 };
        static constexpr core::usize kCommandCapacity{ 512 };

        explicit AssistantPanel( const AssistantPanelCreateInfo& info );

        auto OnRender( core::f32 timeStep ) -> void override;

        ~AssistantPanel() override;

    private:
        // [Internal types]
        struct ChatFile {
            std::filesystem::path mPath{};
            std::string mTitle{};
        };

    private:
        // [Internal usage]
        auto DrawHeader() -> void;
        auto DrawFooter() -> void;
        auto DrawSidebar() -> void;
        auto DrawEmptyChat() -> void;
        auto DrawConnectView() -> void;
        auto DrawConversation() -> void;
        auto DrawCommandPopup() -> void;
        auto DrawPrompt( core::f32 width ) -> void;
        auto DrawAgentPicker( core::f32 width ) -> void;
        auto DrawPermission( const acp::PermissionRequest& request ) -> void;
        auto DrawEntry( const acp::ChatEntry& entry, core::usize index ) -> void;
        auto DrawToolRow( const acp::ChatEntry& tool, core::usize index ) -> void;
        auto DrawToolGroup( eastl::span<const acp::ChatEntry> tools, core::usize first ) -> void;

        /** Sends the prompt, starting the agent first when it is not running. */
        auto Send() -> void;
        auto StartAgent() -> bool;
        auto NewChat() -> void;

        auto SaveChat() -> void;
        auto RefreshChats() -> void;
        auto ClearHistory() -> void;
        auto OpenChat( const ChatFile& chat ) -> void;

        auto SetCommand( AssistantAgent agent, std::string command ) -> void;

        MKT_NODISCARD auto GetChatTitle() const -> std::string;
        MKT_NODISCARD auto GetChatsFolder() const -> std::filesystem::path;
        MKT_NODISCARD auto GetCommand( AssistantAgent agent ) const -> std::string;

    private:
        EditorState* mState{};
        EditorMcp* mMcp{};

        AssistantAgent mAgent{ AssistantAgent::eClaudeCode };
        eastl::unique_ptr<acp::AcpClient> mClient{};
        eastl::array<char, kPromptCapacity> mPrompt{};
        eastl::array<char, kCommandCapacity> mCommand{};

        // A prompt typed before the agent was ready; sent once it is.
        std::string mQueuedPrompt{};

        eastl::vector<ChatFile> mChats{};
        std::filesystem::path mChatPath{};
        std::filesystem::path mChatsFolder{};
        acp::AgentState mSavedState{ acp::AgentState::eStopped };
        core::usize mSavedEntries{};
        core::usize mShownEntries{};

        std::string mConnectStatus{};
        bool mShowSidebar{ true };
        bool mShowConnect{};
        bool mOpenCommandPopup{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_ASSISTANT_PANEL_HH
