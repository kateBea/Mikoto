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


#ifndef MIKOTO_LAYERS_EDITOR_MCP_HH
#define MIKOTO_LAYERS_EDITOR_MCP_HH

#include <filesystem>
#include <string>

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <Mcp/McpCatalog.hh>
#include <Mcp/McpServer.hh>
#include <Mcp/McpSettings.hh>

#include <Layers/EditorContext.hh>

namespace mikoto::editor {

    /** @brief The agent clients the editor writes configurations for. */
    enum class AgentClient : core::u8 {
        eClaudeCode,
        eCodex,
        eCursor,
        eVisualStudioCode,
        eGemini,
        eCount
    };

    /** @brief The editor's MCP server, its tools, and the project's client approvals.
     *
     * Owned by the EditorLayer like its other parts. Requests are answered in Update,
     * once a frame right after undo and redo apply, so tools see the same editor state
     * panels do and their edits land as undo steps.
     */
    class EditorMcp final {
    public:
        explicit EditorMcp( EditorContext& context );

        EditorMcp( const EditorMcp& ) = delete;

        auto operator=( const EditorMcp& ) -> EditorMcp& = delete;

        /** @brief Applies settings, follows the open project and answers queued requests. */
        auto Update() -> void;

        /** @brief Asks the user about a client waiting for approval. */
        auto DrawApprovalPrompt() -> void;

        auto Stop() -> void;

        MKT_NODISCARD auto Start() -> bool;
        MKT_NODISCARD auto IsRunning() const -> bool;

        MKT_NODISCARD auto GetServer() -> mcp::McpServer& { return mServer; }
        MKT_NODISCARD auto GetCatalog() const -> const mcp::Catalog& { return mCatalog; }
        MKT_NODISCARD auto GetEndpoint() const -> std::string { return mServer.GetEndpoint(); }
        MKT_NODISCARD auto GetProjectToken() const -> const std::string& { return mProjectToken; }

        /** @brief The project's agent folder ( <project>/.mikoto ), or empty without a project. */
        MKT_NODISCARD auto GetAgentFolder() const -> std::filesystem::path;

        /**
         * @brief Writes or updates the client's configuration in the project folder.
         * @param client Which agent to configure.
         * @param[out] message What was written, or why it failed.
         * @returns True when the configuration was written.
         */
        MKT_NODISCARD auto WriteClientConfig( AgentClient client, std::string& message ) -> bool;

        /** @brief The configuration as text, for clients configured by hand. */
        MKT_NODISCARD auto GetClientConfigText( AgentClient client ) -> std::string;

        MKT_NODISCARD static auto GetClientName( AgentClient client ) -> std::string_view;

        ~EditorMcp();

    private:
        // [Internal usage]
        auto ApplySettings() -> void;
        auto LoadProjectAccess() -> void;
        auto EnsureProjectToken() -> void;
        auto SaveProjectAccess() const -> void;

        MKT_NODISCARD auto LoadInstructions() const -> std::string;
        MKT_NODISCARD auto MakeOptions() const -> mcp::ServerOptions;

    private:
        EditorContext& mContext;
        mcp::Catalog mCatalog{};
        mcp::McpServer mServer;

        // The settings and project the server was last configured for.
        eastl::optional<mcp::McpSettings> mAppliedSettings{};
        std::filesystem::path mProjectFolder{};
        std::string mProjectToken{};
        eastl::vector<std::string> mApprovedClients{};

        bool mAutoStartTried{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_MCP_HH
