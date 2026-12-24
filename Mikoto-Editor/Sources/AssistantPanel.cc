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
#include <cfloat>
#include <chrono>
#include <fstream>
#include <sstream>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>

#include <imgui.h>

#include <fmt/format.h>

#include <nlohmann/json.hpp>

#include <Text/LocalizationService.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Application/EditorState.hh>
#include <Application/MarkdownView.hh>

#include <Layers/EditorMcp.hh>

#include <Mcp/McpProtocol.hh>

#include <Panels/AssistantPanel.hh>

namespace mikoto::editor {
    static constexpr ImVec2 kDefaultWindowSize{ 460.0f, 720.0f };
    static constexpr core::f32 kSidebarWidth{ 210.0f };
    static constexpr core::f32 kAgentPopupMinWidth{ 200.0f };
    static constexpr core::f32 kContentMaxWidth{ 620.0f };
    static constexpr core::f32 kContentMargin{ 24.0f };
    static constexpr core::f32 kSectionSpacing{ 16.0f };
    static constexpr core::f32 kLogoScale{ 3.0f };
    static constexpr core::f32 kTitleScale{ 1.4f };
    static constexpr core::f32 kPromptLines{ 3.0f };
    static constexpr core::f32 kPromptRounding{ 12.0f };
    static constexpr ImVec2 kPromptPadding{ 14.0f, 12.0f };
    static constexpr core::f32 kFooterLines{ 2.0f };
    static constexpr core::f32 kUserBubbleShare{ 0.85f };
    static constexpr core::f32 kBubbleRounding{ 12.0f };
    static constexpr ImVec2 kBubblePadding{ 12.0f, 8.0f };
    static constexpr core::f32 kEntrySpacing{ 6.0f };
    // Room between the conversation's cards and its edges, the scrollbar's side included.
    static constexpr ImVec2 kConversationPadding{ 10.0f, 4.0f };
    static constexpr core::f32 kErrorBackgroundAlpha{ 0.12f };
    static constexpr eastl::string_view kEditorToolPrefix{ "mikoto: " };
    static constexpr core::f32 kCommandWidth{ 420.0f };
    static constexpr core::usize kTitleLength{ 48 };
    static constexpr core::cstr kAgentPopup{ "##AssistantAgents" };
    static constexpr core::cstr kOptionsPopup{ "##AssistantOptions" };
    static constexpr core::cstr kCommandPopup{ "##AssistantCommand" };
    static constexpr core::cstr kIconGap{ "  " };
    static constexpr std::string_view kChatsFolder{ "Chats" };
    static constexpr std::string_view kChatExtension{ ".json" };
    static constexpr std::string_view kMcpServerName{ "mikoto" };

    static constexpr ImVec4 kErrorColor{ 0.95f, 0.35f, 0.35f, 1.0f };
    static constexpr ImVec4 kDoneColor{ 0.35f, 0.82f, 0.46f, 1.0f };
    static constexpr ImVec4 kBusyColor{ 0.95f, 0.75f, 0.30f, 1.0f };

    struct AssistantAgentInfo {
        core::cstr mIcon{};
        // Saved with chats and in the preferences.
        core::cstr mKey{};
        // Product names are not translated; the custom entry uses a localization key.
        core::cstr mName{};
        core::cstr mLabelKey{};
        // The ACP adapter or mode each agent ships; the user can change it.
        core::cstr mCommand{};
    };

    static constexpr eastl::array<AssistantAgentInfo, static_cast<core::usize>( AssistantAgent::COUNT )> kAgents{ {
        { .mIcon = ICON_MD_TERMINAL, .mKey = "claude-code", .mName = "Claude Code", .mCommand = "npx -y @agentclientprotocol/claude-agent-acp" },
        { .mIcon = ICON_MD_CODE, .mKey = "codex", .mName = "Codex", .mCommand = "npx -y @agentclientprotocol/codex-acp" },
        { .mIcon = ICON_MD_DIAMOND, .mKey = "gemini", .mName = "Gemini CLI", .mCommand = "gemini --experimental-acp" },
        { .mIcon = ICON_MD_DATA_OBJECT, .mKey = "opencode", .mName = "OpenCode", .mCommand = "opencode acp" },
        { .mIcon = ICON_MD_EDIT_NOTE, .mKey = "cursor", .mName = "Cursor", .mCommand = "cursor-agent acp" },
        { .mIcon = ICON_MDI_ROBOT, .mKey = "custom", .mLabelKey = "assistant_panel_agent_custom" },
    } };

    struct AssistantTip {
        core::cstr mIcon{};
        core::cstr mLabelKey{};
    };

    static constexpr eastl::array<AssistantTip, 3> kTips{ {
        { .mIcon = ICON_MD_HUB, .mLabelKey = "assistant_panel_tip_tools" },
        { .mIcon = ICON_MD_UNDO, .mLabelKey = "assistant_panel_tip_undo" },
        { .mIcon = ICON_MD_CHECKLIST, .mLabelKey = "assistant_panel_tip_permissions" },
    } };

    static auto GetAgentInfo( AssistantAgent agent ) -> const AssistantAgentInfo & {
        return kAgents[static_cast<core::usize>( agent )];
    }

    static auto GetAgentName( const AssistantAgentInfo &info ) -> eastl::string {
        return info.mLabelKey ? MKT_LOC( info.mLabelKey ) : eastl::string{ info.mName };
    }

    static auto WithIcon( core::cstr icon, const eastl::string &text ) -> eastl::string {
        return eastl::string{ icon } + kIconGap + text;
    }

    static auto CenteredText( core::cstr text ) -> void {
        const core::f32 width{ ImGui::CalcTextSize( text ).x };

        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + eastl::max( 0.0f, ( ImGui::GetContentRegionAvail().x - width ) * 0.5f ) );
        ImGui::TextUnformatted( text );
    }

    // Tool calls are drawn with an icon for what they do.
    static auto GetToolIcon( const std::string &kind ) -> core::cstr {
        if ( kind == "read" ) return ICON_MD_INFO;
        if ( kind == "edit" ) return ICON_MD_EDIT;
        if ( kind == "delete" ) return ICON_MD_DELETE;
        if ( kind == "move" ) return ICON_MD_MOVE_UP;
        if ( kind == "search" ) return ICON_MD_SEARCH;
        if ( kind == "execute" ) return ICON_MD_PLAY_ARROW;
        if ( kind == "think" ) return ICON_MD_PSYCHOLOGY;
        if ( kind == "fetch" ) return ICON_MD_LINK;
        return ICON_MD_BUILD;
    }

    // Chat entries keep std::string: they are written to and read from JSON as is.
    static auto ToView( const std::string &text ) -> eastl::string_view {
        return { text.data(), text.size() };
    }

    static auto GetStatusIcon( const eastl::string_view status ) -> core::cstr {
        if ( status == "completed" ) return ICON_MD_CHECK;
        if ( status == "failed" ) return ICON_MD_CLOSE;
        return ICON_MD_MORE_HORIZ;
    }

    static auto GetStatusColor( const eastl::string_view status ) -> ImVec4 {
        if ( status == "completed" ) return kDoneColor;
        if ( status == "failed" ) return kErrorColor;
        return kBusyColor;
    }

    using EntryKind = acp::ChatEntry::Kind;

    static constexpr eastl::array<core::cstr, 7> kEntryKindNames{ "user", "agent", "thought", "tool", "plan", "notice", "error" };

    static auto ToJson( const acp::ChatEntry &entry ) -> nlohmann::json {
        return {
            { "kind", kEntryKindNames[static_cast<core::usize>( entry.mKind )] },
            { "text", entry.mText },
            { "tool", entry.mToolId },
            { "toolKind", entry.mToolKind },
            { "status", entry.mStatus },
            { "detail", entry.mDetail },
        };
    }

    static auto FromJson( const nlohmann::json &json ) -> acp::ChatEntry {
        const auto kind{ mcp::GetMember<std::string>( json, "kind", "notice" ) };
        const auto found{ std::ranges::find( kEntryKindNames, std::string_view{ kind } ) };

        return {
            .mKind = found == kEntryKindNames.end() ? EntryKind::eNotice : static_cast<EntryKind>( found - kEntryKindNames.begin() ),
            .mText = mcp::GetMember<std::string>( json, "text", {} ),
            .mToolId = mcp::GetMember<std::string>( json, "tool", {} ),
            .mToolKind = mcp::GetMember<std::string>( json, "toolKind", {} ),
            .mStatus = mcp::GetMember<std::string>( json, "status", {} ),
            .mDetail = mcp::GetMember<std::string>( json, "detail", {} ),
        };
    }

    AssistantPanel::AssistantPanel( const AssistantPanelCreateInfo &info )
        : Panel{ "Assistant", "Assistant", info.mGroup, info.mIsToggleable },
          mState{ info.mState },
          mMcp{ info.mMcp },
          mClient{ eastl::make_unique<acp::AcpClient>() } {
        mPanelIsVisible = false;
    }

    AssistantPanel::~AssistantPanel() {
        SaveChat();
    }

    auto AssistantPanel::GetCommand( const AssistantAgent agent ) const -> std::string {
        const auto &info{ GetAgentInfo( agent ) };
        const auto &commands{ mState->mMcpSettings.mAgentCommands };
        const auto custom{ eastl::find_if( commands.begin(), commands.end(), [&]( const auto &entry ) { return entry.first == info.mKey; } ) };

        return custom != commands.end() ? custom->second : std::string{ info.mCommand ? info.mCommand : "" };
    }

    auto AssistantPanel::SetCommand( const AssistantAgent agent, std::string command ) -> void {
        const auto &info{ GetAgentInfo( agent ) };
        auto &commands{ mState->mMcpSettings.mAgentCommands };
        const auto custom{ eastl::find_if( commands.begin(), commands.end(), [&]( const auto &entry ) { return entry.first == info.mKey; } ) };

        if ( custom != commands.end() ) {
            commands.erase( custom );
        }

        // Only changes from the default are kept, so new defaults reach everyone else.
        if ( command != ( info.mCommand ? info.mCommand : "" ) ) {
            commands.emplace_back( info.mKey, std::move( command ) );
        }
    }

    auto AssistantPanel::GetChatsFolder() const -> std::filesystem::path {
        const auto folder{ mMcp ? mMcp->GetAgentFolder() : std::filesystem::path{} };
        return folder.empty() ? folder : folder / kChatsFolder;
    }

    auto AssistantPanel::GetChatTitle() const -> std::string {
        for ( const auto &entry: mClient->GetEntries() ) {
            if ( entry.mKind == EntryKind::eUser ) {
                auto title{ entry.mText.substr( 0, entry.mText.find( '\n' ) ) };
                return title.size() > kTitleLength ? title.substr( 0, kTitleLength ) + "…" : title;
            }
        }

        return MKT_LOC( "assistant_panel_new_chat" ).c_str();
    }

    auto AssistantPanel::OnRender( core::f32 ) -> void {
        // The agent keeps working while the panel is closed.
        mClient->Update();

        if ( !mQueuedPrompt.empty() && mClient->GetState() == acp::AgentState::eReady ) {
            ( void )mClient->Prompt( mQueuedPrompt );
            mQueuedPrompt.clear();
        }

        // A finished turn is saved with its chat.
        if ( mClient->GetState() != mSavedState ) {
            mSavedState = mClient->GetState();
            SaveChat();
        }

        if ( GetChatsFolder() != mChatsFolder ) {
            mChatsFolder = GetChatsFolder();
            RefreshChats();
        }

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( kDefaultWindowSize, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        if ( mShowSidebar ) {
            if ( ImGui::BeginChild( "AssistantSidebar", { kSidebarWidth, 0.0f }, ImGuiChildFlags_Borders ) ) {
                DrawSidebar();
            }

            ImGui::EndChild();
            ImGui::SameLine();
        }

        if ( ImGui::BeginChild( "AssistantChat", {}, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
            DrawHeader();
            ImGui::Separator();

            if ( mShowConnect ) {
                DrawConnectView();
            }
            else if ( mClient->GetEntries().empty() ) {
                const core::f32 footerHeight{ ImGui::GetTextLineHeightWithSpacing() * kFooterLines + ImGui::GetStyle().ItemSpacing.y };

                if ( ImGui::BeginChild( "AssistantConversation", { 0.0f, -footerHeight } ) ) {
                    DrawEmptyChat();
                }

                ImGui::EndChild();
                DrawFooter();
            }
            else {
                DrawConversation();
            }
        }

        ImGui::EndChild();
        DrawCommandPopup();
        ImGui::End();
    }

    auto AssistantPanel::DrawSidebar() -> void {
        DrawAgentPicker( -FLT_MIN );
        ImGui::Spacing();

        if ( ImGui::Button( WithIcon( ICON_MD_ADD, MKT_LOC( "assistant_panel_new_chat" ) ).c_str(), { -FLT_MIN, 0.0f } ) ) {
            NewChat();
        }

        ImGui::Spacing();
        ImGui::TextDisabled( "%s", MKT_LOC( "assistant_panel_chats" ).c_str() );
        ImGui::Separator();

        if ( mChats.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "assistant_panel_no_chats" ).c_str() );
        }

        for ( const auto &chat: mChats ) {
            ImGui::PushID( chat.mPath.filename().string().c_str() );

            if ( ImGui::Selectable( chat.mTitle.c_str(), chat.mPath == mChatPath && !mShowConnect ) ) {
                OpenChat( chat );
            }

            ImGui::PopID();
        }

        ImGui::Spacing();
        ImGui::Separator();

        if ( ImGui::Selectable( WithIcon( ICON_MD_LINK, MKT_LOC( "assistant_panel_connect" ) ).c_str(), mShowConnect ) ) {
            mShowConnect = !mShowConnect;
        }
    }

    auto AssistantPanel::DrawAgentPicker( core::f32 width ) -> void {
        const auto &current{ GetAgentInfo( mAgent ) };
        const auto label{ WithIcon( current.mIcon, GetAgentName( current ) ) + kIconGap + ICON_MD_EXPAND_MORE + "##AssistantAgent" };

        {
            imgui::ImGuiScopedStyleVar align{ ImGuiStyleVar_ButtonTextAlign, ImVec2{ 0.0f, 0.5f } };

            if ( ImGui::Button( label.c_str(), { width, 0.0f } ) ) {
                ImGui::OpenPopup( kAgentPopup );
            }
        }

        ImGui::SetNextWindowSizeConstraints( { kAgentPopupMinWidth, 0.0f }, { FLT_MAX, FLT_MAX } );

        if ( !ImGui::BeginPopup( kAgentPopup ) ) {
            return;
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "assistant_panel_agent" ).c_str() );

        const core::f32 checkX{ ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - ImGui::CalcTextSize( ICON_MD_CHECK ).x };

        for ( core::usize index{}; index < kAgents.size(); ++index ) {
            const auto agent{ static_cast<AssistantAgent>( index ) };
            const bool selected{ agent == mAgent };

            // Another agent starts a new chat with it.
            if ( ImGui::Selectable( WithIcon( kAgents[index].mIcon, GetAgentName( kAgents[index] ) ).c_str(), selected ) && !selected ) {
                mAgent = agent;
                NewChat();
            }

            if ( selected ) {
                ImGui::SameLine( checkX );
                ImGui::TextUnformatted( ICON_MD_CHECK );
            }
        }

        ImGui::Separator();

        if ( ImGui::Selectable( WithIcon( ICON_MD_SETTINGS, MKT_LOC( "assistant_panel_agent_command" ) ).c_str() ) ) {
            mOpenCommandPopup = true;
        }

        ImGui::EndPopup();
    }

    auto AssistantPanel::DrawCommandPopup() -> void {
        if ( eastl::exchange( mOpenCommandPopup, false ) ) {
            const auto command{ GetCommand( mAgent ) };
            mCommand.fill( '\0' );
            std::copy_n( command.data(), std::min( command.size(), mCommand.size() - 1 ), mCommand.data() );
            ImGui::OpenPopup( kCommandPopup );
        }

        if ( !ImGui::BeginPopup( kCommandPopup ) ) {
            return;
        }

        ImGui::TextUnformatted( WithIcon( GetAgentInfo( mAgent ).mIcon, GetAgentName( GetAgentInfo( mAgent ) ) ).c_str() );
        ImGui::TextDisabled( "%s", MKT_LOC( "assistant_panel_agent_command_help" ).c_str() );
        ImGui::SetNextItemWidth( kCommandWidth );
        ImGui::InputText( "##AgentCommand", mCommand.data(), mCommand.size() );

        if ( imgui::widget::AccentButton( MKT_LOC( "assistant_panel_save" ).c_str() ) ) {
            SetCommand( mAgent, mCommand.data() );
            ImGui::CloseCurrentPopup();
        }

        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "assistant_panel_reset" ).c_str() ) ) {
            SetCommand( mAgent, GetAgentInfo( mAgent ).mCommand ? GetAgentInfo( mAgent ).mCommand : "" );
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }

    auto AssistantPanel::DrawHeader() -> void {
        if ( ImGui::Button( ICON_MD_VIEW_SIDEBAR "##AssistantSidebarToggle" ) ) {
            mShowSidebar = !mShowSidebar;
        }

        ImGui::SetItemTooltip( "%s", MKT_LOC( "assistant_panel_toggle_sidebar" ).c_str() );

        // With the sidebar hidden, the agent picker moves into the header.
        if ( !mShowSidebar ) {
            ImGui::SameLine();
            DrawAgentPicker( 0.0f );
        }

        const auto &style{ ImGui::GetStyle() };
        const std::string title{ mShowConnect ? std::string{ MKT_LOC( "assistant_panel_connect" ).c_str() } : GetChatTitle() };
        const core::f32 titleWidth{ ImGui::CalcTextSize( title.c_str() ).x };
        const core::f32 optionsWidth{ ImGui::CalcTextSize( ICON_MD_MORE_VERT ).x + style.FramePadding.x * 2.0f };

        ImGui::SameLine();
        ImGui::SetCursorPosX( eastl::max( ImGui::GetCursorPosX(), ( ImGui::GetWindowWidth() - titleWidth ) * 0.5f ) );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( title.c_str() );

        // The agent's state, as a dot beside the title.
        const auto state{ mClient->GetState() };

        if ( state != acp::AgentState::eStopped ) {
            ImGui::SameLine();
            const ImVec4 color{ state == acp::AgentState::eFailed ? kErrorColor : state == acp::AgentState::eReady ? kDoneColor : kBusyColor };
            ImGui::TextColored( color, "%s", ICON_MD_FIBER_MANUAL_RECORD );
            ImGui::SetItemTooltip( "%s", MKT_LOC( state == acp::AgentState::eFailed ? "assistant_panel_state_failed" : state == acp::AgentState::eReady ? "assistant_panel_state_ready" : "assistant_panel_state_working" ).c_str() );
        }

        ImGui::SameLine();
        ImGui::SetCursorPosX( eastl::max( ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - style.WindowPadding.x - optionsWidth ) );

        if ( ImGui::Button( ICON_MD_MORE_VERT "##AssistantOptions" ) ) {
            ImGui::OpenPopup( kOptionsPopup );
        }

        ImGui::SetItemTooltip( "%s", MKT_LOC( "assistant_panel_options" ).c_str() );

        if ( !ImGui::BeginPopup( kOptionsPopup ) ) {
            return;
        }

        if ( ImGui::MenuItem( WithIcon( ICON_MD_ADD, MKT_LOC( "assistant_panel_new_chat" ) ).c_str() ) ) {
            NewChat();
        }

        if ( ImGui::MenuItem( WithIcon( ICON_MD_STOP, MKT_LOC( "assistant_panel_stop_agent" ) ).c_str(), nullptr, false, state != acp::AgentState::eStopped ) ) {
            mClient->Stop();
        }

        if ( ImGui::MenuItem( WithIcon( ICON_MD_LINK, MKT_LOC( "assistant_panel_connect" ) ).c_str() ) ) {
            mShowConnect = true;
        }

        ImGui::Separator();

        if ( ImGui::MenuItem( WithIcon( ICON_MD_DELETE_SWEEP, MKT_LOC( "assistant_panel_clear_history" ) ).c_str(), nullptr, false, !mChats.empty() ) ) {
            ClearHistory();
        }

        ImGui::EndPopup();
    }

    auto AssistantPanel::DrawEmptyChat() -> void {
        const auto &style{ ImGui::GetStyle() };
        const auto &agent{ GetAgentInfo( mAgent ) };
        const core::f32 width{ eastl::max( 1.0f, eastl::min( kContentMaxWidth, ImGui::GetContentRegionAvail().x - kContentMargin * 2.0f ) ) };

        // Centre the whole block vertically: logo, title, prompt and tips.
        const core::f32 promptHeight{ ImGui::GetTextLineHeight() * kPromptLines + kPromptPadding.y * 2.0f };
        const core::f32 blockHeight{ ImGui::GetFontSize() * ( kLogoScale + kTitleScale ) + promptHeight +
                                     ImGui::GetTextLineHeightWithSpacing() * static_cast<core::f32>( kTips.size() ) +
                                     kSectionSpacing * 2.0f + style.ItemSpacing.y * 2.0f };

        ImGui::SetCursorPosY( eastl::max( ImGui::GetCursorPosY(), ( ImGui::GetWindowHeight() - blockHeight ) * 0.5f ) );

        {
            imgui::ImGuiScopedTextFont logo{ ImGui::GetFont(), ImGui::GetFontSize() * kLogoScale };
            CenteredText( agent.mIcon );
        }

        {
            imgui::ImGuiScopedTextFont title{ ImGui::GetFont(), ImGui::GetFontSize() * kTitleScale };
            CenteredText( GetAgentName( agent ).c_str() );
        }

        ImGui::Dummy( { 0.0f, kSectionSpacing } );
        ImGui::SetCursorPosX( eastl::max( 0.0f, ( ImGui::GetWindowWidth() - width ) * 0.5f ) );
        DrawPrompt( width );
        ImGui::Dummy( { 0.0f, kSectionSpacing } );

        // Tips share one left edge, and the list as a whole is centred.
        core::f32 tipsWidth{};

        for ( const auto &tip: kTips ) {
            tipsWidth = eastl::max( tipsWidth, ImGui::CalcTextSize( WithIcon( tip.mIcon, MKT_LOC( tip.mLabelKey ) ).c_str() ).x );
        }

        const core::f32 tipsX{ eastl::max( 0.0f, ( ImGui::GetWindowWidth() - tipsWidth ) * 0.5f ) };

        for ( const auto &tip: kTips ) {
            ImGui::SetCursorPosX( tipsX );
            ImGui::TextUnformatted( WithIcon( tip.mIcon, MKT_LOC( tip.mLabelKey ) ).c_str() );
        }
    }

    auto AssistantPanel::DrawConversation() -> void {
        const auto *permission{ mClient->GetPermission() };
        const core::f32 promptHeight{ ImGui::GetTextLineHeight() * kPromptLines + kPromptPadding.y * 2.0f + ImGui::GetStyle().ItemSpacing.y * 2.0f };
        const core::f32 footerHeight{ ImGui::GetTextLineHeightWithSpacing() * kFooterLines };

        bool conversationVisible{};

        {
            imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, kConversationPadding };
            conversationVisible = ImGui::BeginChild( "AssistantConversation", { 0.0f, -( promptHeight + footerHeight ) }, ImGuiChildFlags_AlwaysUseWindowPadding );
        }

        if ( conversationVisible ) {
            const auto entries{ mClient->GetEntries() };

            // Follow new output, unless the user scrolled up to read.
            const bool atBottom{ ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - ImGui::GetTextLineHeight() };

            for ( core::usize index{}; index < entries.size(); ) {
                if ( index > 0 ) {
                    ImGui::Dummy( { 0.0f, kEntrySpacing } );
                }

                // Tool calls in a row are shown together.
                if ( entries[index].mKind == EntryKind::eTool ) {
                    auto end{ index };

                    while ( end < entries.size() && entries[end].mKind == EntryKind::eTool ) {
                        ++end;
                    }

                    DrawToolGroup( entries.subspan( index, end - index ), index );
                    index = end;
                }
                else {
                    DrawEntry( entries[index], index );
                    ++index;
                }
            }

            if ( permission ) {
                DrawPermission( *permission );
            }

            if ( entries.size() != mShownEntries || atBottom ) {
                if ( entries.size() != mShownEntries || mClient->GetState() == acp::AgentState::eWorking ) {
                    ImGui::SetScrollHereY( 1.0f );
                }

                mShownEntries = entries.size();
            }
        }

        ImGui::EndChild();
        DrawPrompt( ImGui::GetContentRegionAvail().x );
        DrawFooter();
    }

    auto AssistantPanel::DrawEntry( const acp::ChatEntry &entry, const core::usize index ) -> void {
        ImGui::PushID( static_cast<int>( index ) );

        switch ( entry.mKind ) {
            case EntryKind::eUser: {
                // The user's messages sit in a bubble on the right, as wide as their text needs.
                const core::f32 available{ ImGui::GetContentRegionAvail().x };
                const core::f32 wrap{ available * kUserBubbleShare - kBubblePadding.x * 2.0f };
                const core::f32 width{ ImGui::CalcTextSize( entry.mText.c_str(), nullptr, false, wrap ).x + kBubblePadding.x * 2.0f + 1.0f };
                ImGui::SetCursorPosX( ImGui::GetCursorPosX() + available - width );

                imgui::ImGuiScopedColor background{ ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) };
                imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_ChildRounding, kBubbleRounding };
                imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, kBubblePadding };

                if ( ImGui::BeginChild( "User", { width, 0.0f }, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
                    ImGui::PushTextWrapPos( 0.0f );
                    ImGui::TextUnformatted( entry.mText.c_str() );
                    ImGui::PopTextWrapPos();
                }

                ImGui::EndChild();
                break;
            }
            case EntryKind::eAgent:
                markdown::Draw( ToView( entry.mText ) );
                break;
            case EntryKind::eThought: {
                imgui::ImGuiScopedColor muted{ ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) };

                if ( ImGui::TreeNodeEx( "Thought", ImGuiTreeNodeFlags_SpanAvailWidth, "%s  %s", ICON_MD_PSYCHOLOGY, MKT_LOC( "assistant_panel_thinking" ).c_str() ) ) {
                    markdown::Draw( ToView( entry.mText ) );
                    ImGui::TreePop();
                }

                break;
            }
            case EntryKind::eTool:
                DrawToolRow( entry, index );
                break;
            case EntryKind::ePlan:
                ImGui::SeparatorText( WithIcon( ICON_MD_CHECKLIST, MKT_LOC( "assistant_panel_plan" ) ).c_str() );
                markdown::Draw( ToView( entry.mText ) );
                break;
            case EntryKind::eNotice: {
                // Notes about the session sit centered, out of the conversation's way.
                const core::f32 width{ ImGui::CalcTextSize( entry.mText.c_str() ).x };
                const core::f32 available{ ImGui::GetContentRegionAvail().x };
                ImGui::SetCursorPosX( ImGui::GetCursorPosX() + eastl::max( 0.0f, ( available - width ) * 0.5f ) );
                imgui::ImGuiScopedColor muted{ ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) };
                ImGui::TextWrapped( "%s", entry.mText.c_str() );
                break;
            }
            case EntryKind::eError: {
                ImVec4 tint{ kErrorColor };
                tint.w = kErrorBackgroundAlpha;

                imgui::ImGuiScopedColor background{ ImGuiCol_ChildBg, tint };
                imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_ChildRounding, kBubbleRounding };
                imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, kBubblePadding };

                if ( ImGui::BeginChild( "Error", {}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
                    imgui::ImGuiScopedColor text{ ImGuiCol_Text, kErrorColor };
                    ImGui::TextUnformatted( ICON_MD_ERROR_OUTLINE );
                    ImGui::SameLine();
                    ImGui::TextWrapped( "%s", entry.mText.c_str() );
                }

                ImGui::EndChild();
                break;
            }
        }

        ImGui::PopID();
    }

    auto AssistantPanel::DrawToolGroup( const eastl::span<const acp::ChatEntry> tools, const core::usize first ) -> void {
        if ( tools.size() == 1 ) {
            DrawToolRow( tools.front(), first );
            return;
        }

        bool running{};
        bool failed{};

        for ( const auto &tool: tools ) {
            running |= tool.mStatus != "completed" && tool.mStatus != "failed";
            failed |= tool.mStatus == "failed";
        }

        // Steps in a row fold into one line that names the latest; it starts open while they run.
        const eastl::string_view status{ running ? "in_progress" : failed ? "failed" : "completed" };
        auto latest{ ToView( tools.back().mText ) };
        latest.remove_prefix( latest.starts_with( kEditorToolPrefix ) ? kEditorToolPrefix.size() : 0 );

        ImGui::PushID( static_cast<int>( first ) );
        ImGui::SetNextItemOpen( running, ImGuiCond_Once );
        const bool open{ ImGui::TreeNodeEx( "##Steps", ImGuiTreeNodeFlags_SpanAvailWidth ) };
        ImGui::SameLine();
        ImGui::TextColored( GetStatusColor( status ), "%s", GetStatusIcon( status ) );
        ImGui::SameLine();
        ImGui::TextDisabled( "%s  ·  %.*s", fmt::format( fmt::runtime( MKT_LOC( "assistant_panel_tool_steps" ).c_str() ), tools.size() ).c_str(),
            static_cast<int>( latest.size() ), latest.data() );

        if ( open ) {
            for ( core::usize index{}; index < tools.size(); ++index ) {
                DrawToolRow( tools[index], first + index );
            }

            ImGui::TreePop();
        }

        ImGui::PopID();
    }

    auto AssistantPanel::DrawToolRow( const acp::ChatEntry &tool, const core::usize index ) -> void {
        ImGui::PushID( static_cast<int>( index ) );

        // The editor's own tools go by their name, under the editor's icon.
        auto title{ ToView( tool.mText ) };
        const bool editor{ title.starts_with( kEditorToolPrefix ) };
        title.remove_prefix( editor ? kEditorToolPrefix.size() : 0 );

        const bool open{ ImGui::TreeNodeEx( "##Tool", ImGuiTreeNodeFlags_SpanAvailWidth ) };
        ImGui::SameLine();
        ImGui::TextColored( GetStatusColor( ToView( tool.mStatus ) ), "%s", GetStatusIcon( ToView( tool.mStatus ) ) );
        ImGui::SameLine();
        ImGui::TextDisabled( "%s", editor ? ICON_MD_WIDGETS : GetToolIcon( tool.mToolKind ) );
        ImGui::SameLine();
        ImGui::TextUnformatted( title.data(), title.data() + title.size() );

        if ( open ) {
            markdown::DrawCode( tool.mDetail.empty() ? eastl::string_view{ "-" } : ToView( tool.mDetail ) );
            ImGui::TreePop();
        }

        ImGui::PopID();
    }

    auto AssistantPanel::DrawPermission( const acp::PermissionRequest &request ) -> void {
        ImGui::SeparatorText( MKT_LOC( "assistant_panel_permission" ).c_str() );
        ImGui::TextWrapped( "%s", request.mTitle.c_str() );

        if ( !request.mDetail.empty() ) {
            imgui::ImGuiScopedColor muted{ ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) };
            ImGui::TextWrapped( "%s", request.mDetail.c_str() );
        }

        // Copied: answering removes the request the reference points into.
        const auto options{ request.mOptions };

        for ( const auto &option: options ) {
            const bool allow{ option.mKind.starts_with( "allow" ) };
            const bool clicked{ allow ? imgui::widget::AccentButton( option.mName.c_str() ) : ImGui::Button( option.mName.c_str() ) };

            if ( clicked ) {
                mClient->AnswerPermission( option.mId );
                break;
            }

            ImGui::SameLine();
        }

        ImGui::NewLine();
    }

    auto AssistantPanel::DrawPrompt( core::f32 width ) -> void {
        const core::f32 sendSize{ ImGui::GetFrameHeight() };
        const bool working{ mClient->GetState() == acp::AgentState::eWorking || mClient->GetState() == acp::AgentState::eStarting };

        const ImVec2 origin{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ width, ImGui::GetTextLineHeight() * kPromptLines + kPromptPadding.y * 2.0f };
        const ImVec2 sendPosition{ origin.x + size.x - sendSize - kPromptPadding.y, origin.y + size.y - sendSize - kPromptPadding.y };

        // A multiline field is a child window that takes the mouse over its whole rectangle,
        // so the box is drawn here and the field stops short of the send button beside it.
        ImGui::GetWindowDrawList()->AddRectFilled( origin, { origin.x + size.x, origin.y + size.y }, ImGui::GetColorU32( ImGuiCol_FrameBg ), kPromptRounding );

        bool entered{};

        {
            const ImVec4 clear{};
            imgui::ImGuiScopedColor frame{ ImGuiCol_FrameBg, clear };
            imgui::ImGuiScopedColor hovered{ ImGuiCol_FrameBgHovered, clear };
            imgui::ImGuiScopedColor active{ ImGuiCol_FrameBgActive, clear };
            imgui::ImGuiScopedColor border{ ImGuiCol_Border, clear };
            imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, kPromptPadding };

            // Enter sends; Ctrl+Enter starts a new line.
            entered = ImGui::InputTextMultiline( "##AssistantPrompt", mPrompt.data(), mPrompt.size(), { sendPosition.x - origin.x, size.y },
                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine );
        }

        // Sending ends the edit: the field takes the keyboard back for the next message.
        if ( entered ) {
            ImGui::SetKeyboardFocusHere( -1 );
        }

        // Multiline inputs have no placeholder: draw one while the prompt is empty.
        if ( mPrompt[0] == '\0' ) {
            ImGui::GetWindowDrawList()->AddText( { origin.x + kPromptPadding.x, origin.y + kPromptPadding.y },
                ImGui::GetColorU32( ImGuiCol_TextDisabled ), MKT_LOC( "assistant_panel_prompt_hint" ).c_str() );
        }

        ImGui::SetCursorScreenPos( sendPosition );
        bool clicked{};

        {
            imgui::ImGuiScopedStyleVar round{ ImGuiStyleVar_FrameRounding, sendSize * 0.5f };
            imgui::ImGuiScopedStyleVar compact{ ImGuiStyleVar_FramePadding, ImVec2{} };

            // While the agent works, the button stops the turn.
            clicked = ImGui::Button( working ? ICON_MD_STOP "##AssistantSend" : ICON_MD_ARROW_FORWARD "##AssistantSend", { sendSize, sendSize } );
        }

        ImGui::SetItemTooltip( "%s", MKT_LOC( working ? "assistant_panel_stop_turn" : "assistant_panel_send" ).c_str() );

        if ( clicked && working ) {
            mClient->Cancel();
        }
        else if ( ( clicked || entered ) && !working ) {
            Send();
        }

        ImGui::SetCursorScreenPos( { origin.x, origin.y + size.y } );
        ImGui::Dummy( {} );
    }

    auto AssistantPanel::DrawConnectView() -> void {
        if ( !mMcp ) {
            return;
        }

        ImGui::SeparatorText( MKT_LOC( "preferences_mcp_server" ).c_str() );

        if ( mMcp->IsRunning() ) {
            ImGui::TextWrapped( MKT_LOC( "preferences_mcp_running" ).c_str(), mMcp->GetEndpoint().c_str() );
        }
        else {
            ImGui::TextDisabled( "%s", MKT_LOC( "preferences_mcp_stopped" ).c_str() );
            ImGui::SameLine();

            if ( ImGui::SmallButton( MKT_LOC( "preferences_mcp_start" ).c_str() ) && !mMcp->Start() ) {
                mConnectStatus = MKT_LOC( "preferences_mcp_start_failed" ).c_str();
            }
        }

        ImGui::SeparatorText( MKT_LOC( "assistant_panel_clients" ).c_str() );
        ImGui::TextWrapped( "%s", MKT_LOC( "assistant_panel_clients_help" ).c_str() );

        if ( ImGui::BeginTable( "AgentClients", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg ) ) {
            for ( core::usize index{}; index < static_cast<core::usize>( AgentClient::eCount ); ++index ) {
                const auto client{ static_cast<AgentClient>( index ) };
                const auto name{ EditorMcp::GetClientName( client ) };
                ImGui::PushID( static_cast<int>( index ) );
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( name.data(), name.data() + name.size() );
                ImGui::TableNextColumn();

                if ( imgui::widget::IconLabelButton( "WriteConfig", ICON_MD_SAVE, MKT_LOC( "assistant_panel_write_config" ), false, { 0.0f, ImGui::GetFrameHeight() } ) ) {
                    ( void )mMcp->WriteClientConfig( client, mConnectStatus );
                }

                ImGui::TableNextColumn();

                if ( imgui::widget::IconLabelButton( "CopyConfig", ICON_MD_CONTENT_COPY, MKT_LOC( "assistant_panel_copy_config" ), false, { 0.0f, ImGui::GetFrameHeight() } ) ) {
                    ImGui::SetClipboardText( mMcp->GetClientConfigText( client ).c_str() );
                    mConnectStatus = MKT_LOC( "assistant_panel_copied" ).c_str();
                }

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        if ( !mConnectStatus.empty() ) {
            ImGui::TextWrapped( "%s", mConnectStatus.c_str() );
        }

        ImGui::SeparatorText( MKT_LOC( "assistant_panel_connected" ).c_str() );
        const auto clients{ mMcp->GetServer().GetClients() };

        if ( clients.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "assistant_panel_no_clients" ).c_str() );
            return;
        }

        if ( !ImGui::BeginTable( "ConnectedClients", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg ) ) {
            return;
        }

        // Copied: forgetting a client changes the list.
        std::string forget{};

        for ( const auto &client: clients ) {
            ImGui::PushID( client.mName.c_str() );
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( client.mVersion.empty() ? client.mName.c_str() : fmt::format( "{} {}", client.mName, client.mVersion ).c_str() );
            ImGui::TableNextColumn();

            switch ( client.mTrust ) {
                case mcp::ClientTrust::eTrusted: ImGui::TextUnformatted( MKT_LOC( "assistant_panel_client_panel" ).c_str() ); break;
                case mcp::ClientTrust::eApproved: ImGui::TextColored( kDoneColor, "%s", MKT_LOC( "assistant_panel_client_approved" ).c_str() ); break;
                case mcp::ClientTrust::ePending: ImGui::TextColored( kBusyColor, "%s", MKT_LOC( "assistant_panel_client_pending" ).c_str() ); break;
                case mcp::ClientTrust::eDenied: ImGui::TextColored( kErrorColor, "%s", MKT_LOC( "assistant_panel_client_denied" ).c_str() ); break;
            }

            ImGui::TableNextColumn();
            ImGui::Text( MKT_LOC( "assistant_panel_client_calls" ).c_str(), static_cast<int>( client.mCalls ) );
            ImGui::TableNextColumn();

            if ( client.mTrust == mcp::ClientTrust::eApproved && ImGui::SmallButton( MKT_LOC( "assistant_panel_forget" ).c_str() ) ) {
                forget = client.mName;
            }

            ImGui::PopID();
        }

        ImGui::EndTable();

        if ( !forget.empty() ) {
            mMcp->GetServer().ForgetClient( forget );
        }
    }

    auto AssistantPanel::DrawFooter() -> void {
        imgui::ImGuiScopedColor muted{ ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) };
        ImGui::TextWrapped( "%s", MKT_LOC( "assistant_panel_disclaimer" ).c_str() );
    }

    auto AssistantPanel::Send() -> void {
        const std::string text{ mPrompt.data() };

        if ( text.empty() ) {
            return;
        }

        const auto state{ mClient->GetState() };

        if ( state == acp::AgentState::eStopped || state == acp::AgentState::eFailed ) {
            if ( !StartAgent() ) {
                return;
            }
        }

        // Sent at once when a session waits, or as soon as the agent is ready.
        if ( !mClient->Prompt( text ) ) {
            mQueuedPrompt = text;
        }

        mPrompt.fill( '\0' );
    }

    auto AssistantPanel::StartAgent() -> bool {
        if ( mChatPath.empty() ) {
            const auto stamp{ std::chrono::system_clock::now().time_since_epoch().count() };
            mChatPath = GetChatsFolder().empty() ? std::filesystem::path{} : GetChatsFolder() / fmt::format( "{}{}", stamp, kChatExtension );
        }

        acp::AgentLaunch launch{ .mCommand = GetCommand( mAgent ) };
        const auto agentFolder{ mMcp ? mMcp->GetAgentFolder() : std::filesystem::path{} };
        launch.mFolder = agentFolder.empty() ? std::filesystem::current_path() : agentFolder.parent_path();

        // The agent reaches the editor through the MCP server, trusted with the session token.
        if ( mMcp && ( mMcp->IsRunning() || mMcp->Start() ) ) {
            launch.mHttpServers.push_back( {
                { "type", "http" },
                { "name", kMcpServerName },
                { "url", mMcp->GetEndpoint() },
                { "headers", nlohmann::json::array( { { { "name", "Authorization" }, { "value", fmt::format( "Bearer {}", mMcp->GetServer().GetSessionToken() ) } } } ) },
            } );
        }

        return mClient->Start( launch );
    }

    auto AssistantPanel::NewChat() -> void {
        SaveChat();
        mClient->Stop();
        mClient = eastl::make_unique<acp::AcpClient>();
        mChatPath.clear();
        mQueuedPrompt.clear();
        mShownEntries = 0;
        mSavedEntries = 0;
        mShowConnect = false;
        RefreshChats();
    }

    auto AssistantPanel::RefreshChats() -> void {
        mChats.clear();
        const auto folder{ GetChatsFolder() };
        std::error_code error{};

        if ( folder.empty() || !std::filesystem::is_directory( folder, error ) ) {
            return;
        }

        for ( const auto &file: std::filesystem::directory_iterator{ folder, error } ) {
            if ( file.path().extension() != kChatExtension ) {
                continue;
            }

            std::ifstream stream{ file.path(), std::ios::binary };

            try {
                const auto chat{ nlohmann::json::parse( stream ) };
                mChats.push_back( { .mPath = file.path(), .mTitle = mcp::GetMember<std::string>( chat, "title", file.path().stem().string() ) } );
            } catch ( const nlohmann::json::exception & ) {
            }
        }

        // Newest first: files are named by the time the chat began.
        eastl::sort( mChats.begin(), mChats.end(), []( const ChatFile &left, const ChatFile &right ) { return left.mPath.filename() > right.mPath.filename(); } );
    }

    auto AssistantPanel::SaveChat() -> void {
        const auto entries{ mClient ? mClient->GetEntries() : eastl::span<const acp::ChatEntry>{} };

        if ( mChatPath.empty() || entries.size() == mSavedEntries || eastl::none_of( entries.begin(), entries.end(), []( const auto &entry ) { return entry.mKind == EntryKind::eUser; } ) ) {
            return;
        }

        nlohmann::json list = nlohmann::json::array();

        for ( const auto &entry: entries ) {
            list.push_back( ToJson( entry ) );
        }

        const nlohmann::json chat{ { "agent", GetAgentInfo( mAgent ).mKey }, { "title", GetChatTitle() }, { "entries", std::move( list ) } };
        std::error_code error{};
        std::filesystem::create_directories( mChatPath.parent_path(), error );
        std::ofstream file{ mChatPath, std::ios::binary | std::ios::trunc };
        file << chat.dump( 1 );

        if ( file ) {
            mSavedEntries = entries.size();
        }

        if ( eastl::none_of( mChats.begin(), mChats.end(), [&]( const ChatFile &known ) { return known.mPath == mChatPath; } ) ) {
            file.close();
            RefreshChats();
        }
    }

    auto AssistantPanel::OpenChat( const ChatFile &chat ) -> void {
        SaveChat();
        mClient->Stop();
        mShowConnect = false;

        std::ifstream stream{ chat.mPath, std::ios::binary };
        eastl::vector<acp::ChatEntry> entries{};

        try {
            const auto document{ nlohmann::json::parse( stream ) };

            for ( const auto &entry: mcp::GetMember<nlohmann::json>( document, "entries", nlohmann::json::array() ) ) {
                entries.push_back( FromJson( entry ) );
            }

            const auto agent{ mcp::GetMember<std::string>( document, "agent", {} ) };

            for ( core::usize index{}; index < kAgents.size(); ++index ) {
                if ( agent == kAgents[index].mKey ) {
                    mAgent = static_cast<AssistantAgent>( index );
                }
            }
        } catch ( const nlohmann::json::exception & ) {
        }

        // A reopened chat continues in a new session of its agent, below the old messages.
        mClient = eastl::make_unique<acp::AcpClient>();
        mClient->SetEntries( eastl::move( entries ) );
        mChatPath = chat.mPath;
        mSavedEntries = mClient->GetEntries().size();
        mShownEntries = 0;
    }

    auto AssistantPanel::ClearHistory() -> void {
        std::error_code error{};

        for ( const auto &chat: mChats ) {
            std::filesystem::remove( chat.mPath, error );
        }

        mChatPath.clear();
        mSavedEntries = 0;
        NewChat();
    }
}// namespace mikoto::editor
