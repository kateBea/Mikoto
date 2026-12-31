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


#include <fstream>
#include <sstream>

#include <imgui.h>

#include <nlohmann/json.hpp>
#include <toml++/toml.hpp>

#include <fmt/format.h>

#include <ImGui/ImGuiWidget.hh>

#include <Logging/Logger.hh>

#include <Text/LocalizationService.hh>

#include <Mcp/McpTools.hh>

#include <Layers/EditorMcp.hh>

namespace mikoto::editor {

    static constexpr std::string_view kAgentFolder{ ".mikoto" };
    static constexpr std::string_view kAccessFile{ "Mcp.toml" };
    static constexpr std::string_view kProjectInstructionsFile{ "AgentInstructions.md" };
    static constexpr std::string_view kEngineInstructionsPath{ "Resources/Editor/Assistant/Instructions.md" };
    static constexpr std::string_view kServerKey{ "mikoto" };
    static constexpr core::i32 kJsonIndent{ 2 };
    static constexpr float kPromptWidth{ 460.0f };
    static constexpr float kPromptMargin{ 32.0f };

    static auto ReadText( const std::filesystem::path& path ) -> eastl::optional<std::string> {
        std::ifstream file{ path, std::ios::binary };

        if ( !file ) {
            return eastl::nullopt;
        }

        std::ostringstream text{};
        text << file.rdbuf();
        return text.str();
    }

    static auto WriteText( const std::filesystem::path& path, const std::string_view text ) -> bool {
        std::error_code error{};
        std::filesystem::create_directories( path.parent_path(), error );
        std::ofstream file{ path, std::ios::binary | std::ios::trunc };
        file.write( text.data(), static_cast<std::streamsize>( text.size() ) );
        return static_cast<bool>( file );
    }

    EditorMcp::EditorMcp( EditorContext& context )
        : mContext{ context }, mServer{ mCatalog } {
        mcp::RegisterSessionTools( mCatalog, mContext );
        mcp::RegisterSceneTools( mCatalog, mContext );
        mcp::RegisterAssetTools( mCatalog, mContext );
        mcp::RegisterScriptTools( mCatalog, mContext );
        mcp::RegisterPlayTools( mCatalog, mContext );
        mcp::RegisterViewTools( mCatalog, mContext );
        mcp::RegisterDiagnosticTools( mCatalog, mContext );
        mcp::RegisterHistoryTools( mCatalog, mContext );
        mcp::RegisterResources( mCatalog, mContext );

        mServer.SetAccessCallback( [this]( const eastl::span<const std::string> approved ) {
            mApprovedClients.assign( approved.begin(), approved.end() );
            SaveProjectAccess();
        } );
    }

    EditorMcp::~EditorMcp() {
        mServer.Stop();
    }

    auto EditorMcp::Start() -> bool {
        return mServer.Start( MakeOptions() );
    }

    auto EditorMcp::Stop() -> void {
        mServer.Stop();
    }

    auto EditorMcp::IsRunning() const -> bool {
        return mServer.IsRunning();
    }

    auto EditorMcp::Update() -> void {
        const auto projectFolder{ GetAgentFolder() };

        if ( projectFolder != mProjectFolder ) {
            mProjectFolder = projectFolder;
            LoadProjectAccess();
            mAppliedSettings.reset();
        }

        ApplySettings();

        if ( mServer.IsRunning() ) {
            EnsureProjectToken();
        }

        mServer.Update();
    }

    auto EditorMcp::ApplySettings() -> void {
        const auto& settings{ mContext.mEditorState->mMcpSettings };

        if ( mAppliedSettings && *mAppliedSettings == settings ) {
            return;
        }

        const bool portChanged{ mAppliedSettings && mAppliedSettings->mPort != settings.mPort };
        mAppliedSettings = settings;

        if ( portChanged && mServer.IsRunning() ) {
            mServer.Stop();
            ( void )Start();
            return;
        }

        mServer.SetOptions( MakeOptions() );

        if ( settings.mAutoStart && !mAutoStartTried && !mServer.IsRunning() ) {
            // Tried once: a taken port is reported, not retried every frame.
            mAutoStartTried = true;
            ( void )Start();
        }
    }

    auto EditorMcp::MakeOptions() const -> mcp::ServerOptions {
        const auto& settings{ mContext.mEditorState->mMcpSettings };

        return mcp::ServerOptions{
            .mPort = settings.mPort,
            .mFilter = {
                .mReadOnly = settings.mReadOnly,
                .mAllowCode = settings.mAllowCode,
                .mDisabled = settings.mDisabledTools,
            },
            .mInstructions = LoadInstructions(),
            .mToolSearch = settings.mToolSearch,
        };
    }

    auto EditorMcp::LoadInstructions() const -> std::string {
        auto instructions{ ReadText( std::filesystem::path{ kEngineInstructionsPath } ).value_or( std::string{} ) };

        if ( mProjectFolder.empty() ) {
            return instructions;
        }

        if ( const auto project{ ReadText( mProjectFolder / kProjectInstructionsFile ) } ) {
            instructions += "\n\n# This project\n\n";
            instructions += *project;
        }

        return instructions;
    }

    auto EditorMcp::GetAgentFolder() const -> std::filesystem::path {
        if ( !mContext.mProject ) {
            return {};
        }

        const auto projectFile{ mContext.mProject->GetLocation().GetPathTyped<std::filesystem::path>() };
        return projectFile.parent_path() / kAgentFolder;
    }

    auto EditorMcp::LoadProjectAccess() -> void {
        mProjectToken.clear();
        mApprovedClients.clear();

        if ( mProjectFolder.empty() ) {
            mServer.SetProjectAccess( {}, {} );
            return;
        }

        if ( const auto text{ ReadText( mProjectFolder / kAccessFile ) } ) {
            const auto result{ toml::parse( *text ) };

            if ( !result.failed() ) {
                const auto& table{ result.table() };
                mProjectToken = table["token"].value_or( std::string{} );

                if ( const auto* approved{ table["approved_clients"].as_array() } ) {
                    for ( const auto& name: *approved ) {
                        if ( const auto value{ name.value<std::string>() } ) {
                            mApprovedClients.push_back( *value );
                        }
                    }
                }
            }
        }

        mServer.SetProjectAccess( mProjectToken, mApprovedClients );
    }

    auto EditorMcp::EnsureProjectToken() -> void {
        // A project gets its token once the server runs or a client is configured for it.
        if ( !mProjectToken.empty() || mProjectFolder.empty() ) {
            return;
        }

        mProjectToken = mcp::MakeRandomToken();
        SaveProjectAccess();
        mServer.SetProjectAccess( mProjectToken, mApprovedClients );
    }

    auto EditorMcp::SaveProjectAccess() const -> void {
        if ( mProjectFolder.empty() ) {
            return;
        }

        toml::array approved{};

        for ( const auto& name: mApprovedClients ) {
            approved.push_back( name );
        }

        const toml::table table{
            { "token", mProjectToken },
            { "approved_clients", std::move( approved ) },
        };

        std::ostringstream text{};
        text << "# Written by the Mikoto editor: the MCP token agents use for this project, and the\n"
             << "# clients approved to use it. Keep it out of version control.\n"
             << table << "\n";

        if ( !WriteText( mProjectFolder / kAccessFile, text.str() ) ) {
            MKT_CORE_LOGGER_ERROR( "Assistant: cannot write {}.", ( mProjectFolder / kAccessFile ).string() );
        }
    }

    auto EditorMcp::DrawApprovalPrompt() -> void {
        const auto* pending{ mServer.GetPendingClient() };
        const auto title{ MKT_LOC( "assistant_approval_title" ) };

        if ( pending && !ImGui::IsPopupOpen( title.c_str() ) ) {
            ImGui::OpenPopup( title.c_str() );
        }

        const auto* viewport{ ImGui::GetMainViewport() };
        const float width{ eastl::min( kPromptWidth, eastl::max( 1.0f, viewport->WorkSize.x - kPromptMargin ) ) };
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSizeConstraints( { width, 0.0f }, { width, eastl::max( 1.0f, viewport->WorkSize.y - kPromptMargin ) } );

        if ( !imgui::widget::BeginDialog( title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
            return;
        }

        if ( !pending ) {
            ImGui::CloseCurrentPopup();
            imgui::widget::EndDialog();
            return;
        }

        // Copied: resolving the client changes the list the pointer points into.
        const std::string name{ pending->mName };
        const std::string label{ pending->mVersion.empty() ? name : fmt::format( "{} {}", name, pending->mVersion ) };
        ImGui::TextWrapped( MKT_LOC( "assistant_approval_message" ).c_str(), label.c_str() );
        ImGui::Spacing();
        ImGui::TextDisabled( "%s", MKT_LOC( "assistant_approval_note" ).c_str() );
        ImGui::Spacing();

        const float buttonWidth{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f };

        if ( imgui::widget::AccentButton( MKT_LOC( "assistant_approval_allow" ).c_str(), { buttonWidth, 0.0f } ) ) {
            mServer.ResolveClient( name, true );
            ImGui::CloseCurrentPopup();
        }

        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "assistant_approval_deny" ).c_str(), { buttonWidth, 0.0f } ) ) {
            mServer.ResolveClient( name, false );
            ImGui::CloseCurrentPopup();
        }

        imgui::widget::EndDialog();
    }

    auto EditorMcp::GetClientName( const AgentClient client ) -> std::string_view {
        switch ( client ) {
            case AgentClient::eClaudeCode: return "Claude Code";
            case AgentClient::eCodex: return "Codex";
            case AgentClient::eCursor: return "Cursor";
            case AgentClient::eVisualStudioCode: return "Visual Studio Code";
            case AgentClient::eGemini: return "Gemini CLI";
            case AgentClient::eCount: break;
        }

        return {};
    }

    // Where each client reads a project's MCP servers, relative to the project folder.
    static auto GetConfigPath( const AgentClient client ) -> std::string_view {
        switch ( client ) {
            case AgentClient::eClaudeCode: return ".mcp.json";
            case AgentClient::eCodex: return ".codex/config.toml";
            case AgentClient::eCursor: return ".cursor/mcp.json";
            case AgentClient::eVisualStudioCode: return ".vscode/mcp.json";
            case AgentClient::eGemini: return ".gemini/settings.json";
            case AgentClient::eCount: break;
        }

        return {};
    }

    // The JSON clients differ in the servers key and in how they name the URL.
    static auto MakeJsonEntry( const AgentClient client, const std::string& url, const std::string& authorization ) -> nlohmann::json {
        const nlohmann::json headers{ { "Authorization", authorization } };

        switch ( client ) {
            case AgentClient::eGemini: return { { "httpUrl", url }, { "headers", headers } };
            case AgentClient::eCursor: return { { "url", url }, { "headers", headers } };
            default: return { { "type", "http" }, { "url", url }, { "headers", headers } };
        }
    }

    static auto GetServersKey( const AgentClient client ) -> std::string_view {
        return client == AgentClient::eVisualStudioCode ? "servers" : "mcpServers";
    }

    auto EditorMcp::GetClientConfigText( const AgentClient client ) -> std::string {
        EnsureProjectToken();
        const auto url{ mServer.GetEndpoint() };
        const auto authorization{ fmt::format( "Bearer {}", mProjectToken ) };

        if ( client == AgentClient::eCodex ) {
            return fmt::format( "[mcp_servers.{}]\nurl = \"{}\"\nhttp_headers = {{ \"Authorization\" = \"{}\" }}\n", kServerKey, url, authorization );
        }

        nlohmann::json config{};
        config[std::string{ GetServersKey( client ) }][std::string{ kServerKey }] = MakeJsonEntry( client, url, authorization );
        return config.dump( kJsonIndent );
    }

    auto EditorMcp::WriteClientConfig( const AgentClient client, std::string& message ) -> bool {
        EnsureProjectToken();

        if ( mProjectFolder.empty() ) {
            message = MKT_LOC( "assistant_config_no_project" ).c_str();
            return false;
        }

        const auto path{ mProjectFolder.parent_path() / GetConfigPath( client ) };
        const auto url{ mServer.GetEndpoint() };
        const auto authorization{ fmt::format( "Bearer {}", mProjectToken ) };
        std::string text{};

        // Existing files keep their other servers and settings: only Mikoto's entry changes.
        if ( client == AgentClient::eCodex ) {
            toml::table table{};

            if ( const auto existing{ ReadText( path ) } ) {
                auto result{ toml::parse( *existing ) };

                if ( result.failed() ) {
                    message = fmt::format( "{} is not valid TOML; fix it or add the entry by hand.", path.string() );
                    return false;
                }

                table = std::move( result ).table();
            }

            if ( !table.contains( "mcp_servers" ) ) {
                table.insert( "mcp_servers", toml::table{} );
            }

            table["mcp_servers"].as_table()->insert_or_assign( kServerKey, toml::table{
                                                                               { "url", url },
                                                                               { "http_headers", toml::table{ { "Authorization", authorization } } },
                                                                           } );
            std::ostringstream stream{};
            stream << table << "\n";
            text = stream.str();
        }
        else {
            nlohmann::json config = nlohmann::json::object();

            if ( const auto existing{ ReadText( path ) } ) {
                try {
                    config = nlohmann::json::parse( *existing );
                } catch ( const nlohmann::json::parse_error& ) {
                    message = fmt::format( "{} is not valid JSON; fix it or add the entry by hand.", path.string() );
                    return false;
                }
            }

            config[std::string{ GetServersKey( client ) }][std::string{ kServerKey }] = MakeJsonEntry( client, url, authorization );
            text = config.dump( kJsonIndent ) + "\n";
        }

        if ( !WriteText( path, text ) ) {
            message = fmt::format( "Cannot write {}.", path.string() );
            return false;
        }

        message = fmt::format( "Wrote {}.", path.string() );
        return true;
    }
}// namespace mikoto::editor
