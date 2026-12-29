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
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <imgui.h>

#include <Application/MarkdownView.hh>

#include <Mcp/AcpClient.hh>
#include <Mcp/McpCatalog.hh>

#include <Panels/Panel.hh>

#include <Renderer/Rhi/Texture.hh>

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
            core::i64 mTime{}; /**< When it began, in seconds since 1970. */
        };

        /** What a name in an answer stands for. */
        struct KnownName {
            enum class Kind : core::u8 {
                ePass,
                eImage,
                eFile,
            };

            Kind mKind{};
            eastl::string mPlace{}; /**< The pass to show, or the file to open. */
        };

        struct AttachedPicture {
            eastl::string mName{};
            acp::Picture mPicture{};
        };

        /** Several entries drawn as one: an answer, or tool calls in a row. */
        struct Section {
            core::usize mFirst{};
            core::usize mCount{};
        };

    private:
        // [Internal usage]

        // The window.
        auto DrawWindow() -> void;
        auto DrawSidebar() -> void;
        auto DrawChatList() -> void;
        auto DrawHeader() -> void;
        auto DrawOptionsMenu() -> void;
        auto DrawAgentPicker( core::f32 width ) -> void;
        auto DrawCommandPopup() -> void;
        auto DrawConnectView() -> void;
        auto DrawClients() -> void;
        auto DrawEmptyChat() -> void;

        // The conversation.
        auto DrawConversation() -> void;
        auto DrawSection( const Section& section, bool isLast ) -> void;
        auto DrawEntry( const acp::ChatEntry& entry ) -> void;
        auto DrawQuestion( const acp::ChatEntry& entry ) const -> void;
        auto DrawTools( const Section& section, bool isWaiting ) -> void;
        auto DrawAnswerEnd( const Section& section ) -> void;
        auto DrawPermission( const acp::PermissionRequest& request ) -> void;
        auto DrawProgress( eastl::string_view text ) const -> void;

        // The input.
        auto DrawPrompt( core::f32 width ) -> void;
        auto DrawPictures() -> void;
        auto DrawPictureMenu() -> void;
        auto DrawChoices() -> void;

        MKT_NODISCARD auto GetPromptLineCount( core::f32 width ) const -> core::f32;
        MKT_NODISCARD auto GetPromptHeight( core::f32 width ) const -> core::f32;
        MKT_NODISCARD auto GetSections() const -> eastl::vector<Section>;

        /** What the editor can open of what an answer names. */
        MKT_NODISCARD auto FindTool( const std::string &title ) const -> const mcp::Tool *;
        MKT_NODISCARD auto GetToolTitle( const std::string &title ) const -> std::string;
        MKT_NODISCARD auto FindTarget( eastl::string_view name ) const -> eastl::optional<markdown::Target>;

        /** Learns the passes and images that exist, and where they are declared. */
        auto UpdateNames() -> void;

        /** Waits for the picture that was asked of the scene view. */
        auto UpdateCapture() -> void;
        auto AttachFile() -> void;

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
        eastl::vector<AttachedPicture> mPictures{};

        // A picture that the scene view still has to save.
        std::filesystem::path mCapturePath{};
        core::f64 mCaptureTime{};
        bool mIsCaptureAccepted{};

        // What the user chose for an agent, chosen again in its next session.
        ankerl::unordered_dense::map<std::string, std::string> mWantedOptions{};

        eastl::vector<ChatFile> mChats{};
        std::filesystem::path mChatPath{};
        std::filesystem::path mChatsFolder{};
        acp::AgentState mSavedState{ acp::AgentState::eStopped };
        core::usize mSavedEntries{};
        core::usize mShownEntries{};
        core::u32 mFramesToEnd{}; /**< The conversation scrolls to its end for as many. */
        ImGuiTextFilter mChatFilter{};

        // Sections out of sight are only as high as they were when they were last drawn.
        eastl::vector<core::f32> mHeights{};
        core::f32 mHeightsWidth{};

        ankerl::unordered_dense::map<eastl::string, KnownName> mNames{};
        core::u64 mNamesRevision{};
        core::f64 mNamesTime{};

        renderer::rhi::TextureHandle mLogo{};
        std::string mConnectStatus{};
        bool mShowSidebar{ true };
        bool mShowConnect{};
        bool mOpenCommandPopup{};
        bool mIsLogoLoaded{};
        bool mFocusesPrompt{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_ASSISTANT_PANEL_HH
