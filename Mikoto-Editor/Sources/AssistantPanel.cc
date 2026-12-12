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

#include <cfloat>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/string.h>

#include <imgui.h>

#include <Core/LocalizationService.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/Utility.hh>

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
    static constexpr core::cstr kAgentPopup{ "##AssistantAgents" };
    static constexpr core::cstr kOptionsPopup{ "##AssistantOptions" };
    static constexpr core::cstr kIconGap{ "  " };

    struct AssistantAgentInfo {
        core::cstr mIcon{};
        // Product names are not translated; Mikoto's own entries use a localization key.
        core::cstr mName{};
        core::cstr mLabelKey{};
    };

    static constexpr eastl::array<AssistantAgentInfo, static_cast<core::usize>( AssistantAgent::COUNT )> kAgents{ {
        { .mIcon = ICON_MD_AUTO_AWESOME, .mLabelKey = "assistant_panel_agent_mikoto" },
        { .mIcon = ICON_MD_TERMINAL, .mName = "Claude Code" },
        { .mIcon = ICON_MD_CODE, .mName = "Codex" },
        { .mIcon = ICON_MD_EDIT_NOTE, .mName = "Cursor" },
        { .mIcon = ICON_MD_DATA_OBJECT, .mName = "OpenCode" },
        { .mIcon = ICON_MD_BOLT, .mName = "Antigravity" },
        { .mIcon = ICON_MD_SMART_TOY, .mLabelKey = "assistant_panel_agent_custom" },
    } };

    struct AssistantTip {
        core::cstr mIcon{};
        core::cstr mLabelKey{};
    };

    static constexpr eastl::array<AssistantTip, 3> kTips{ {
        { .mIcon = ICON_MD_CHECKLIST, .mLabelKey = "assistant_panel_tip_steps" },
        { .mIcon = ICON_MD_SCHOOL, .mLabelKey = "assistant_panel_tip_concepts" },
        { .mIcon = ICON_MD_VISIBILITY_OFF, .mLabelKey = "assistant_panel_tip_privacy" },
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

    AssistantPanel::AssistantPanel( const AssistantPanelCreateInfo &info )
        : Panel{ "Assistant", "Assistant", info.mGroup, info.mIsToggleable } {
        mPanelIsVisible = false;
    }

    auto AssistantPanel::OnRender( core::f32 ) -> void {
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

            // The disclaimer stays pinned below the conversation.
            const core::f32 footerHeight{ ImGui::GetTextLineHeightWithSpacing() * kFooterLines + ImGui::GetStyle().ItemSpacing.y };

            if ( ImGui::BeginChild( "AssistantConversation", { 0.0f, -footerHeight } ) ) {
                DrawEmptyChat();
            }

            ImGui::EndChild();
            DrawFooter();
        }

        ImGui::EndChild();
        ImGui::End();
    }

    auto AssistantPanel::DrawSidebar() -> void {
        DrawAgentPicker( -FLT_MIN );

        ImGui::Spacing();
        ImGui::TextDisabled( "%s", MKT_LOC( "assistant_panel_chats" ).c_str() );
        ImGui::Separator();
        ImGui::TextDisabled( "%s", MKT_LOC( "assistant_panel_no_chats" ).c_str() );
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

            if ( ImGui::Selectable( WithIcon( kAgents[index].mIcon, GetAgentName( kAgents[index] ) ).c_str(), selected ) ) {
                mAgent = agent;
            }

            if ( selected ) {
                ImGui::SameLine( checkX );
                ImGui::TextUnformatted( ICON_MD_CHECK );
            }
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
        // Copied: Translate returns the key itself when a translation is missing.
        const eastl::string title{ MKT_LOC( "assistant_panel_new_chat" ) };
        const core::f32 titleWidth{ ImGui::CalcTextSize( title.c_str() ).x };
        const core::f32 optionsWidth{ ImGui::CalcTextSize( ICON_MD_MORE_VERT ).x + style.FramePadding.x * 2.0f };

        ImGui::SameLine();
        ImGui::SetCursorPosX( eastl::max( ImGui::GetCursorPosX(), ( ImGui::GetWindowWidth() - titleWidth ) * 0.5f ) );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( title.c_str() );

        ImGui::SameLine();
        ImGui::SetCursorPosX( eastl::max( ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - style.WindowPadding.x - optionsWidth ) );

        if ( ImGui::Button( ICON_MD_MORE_VERT "##AssistantOptions" ) ) {
            ImGui::OpenPopup( kOptionsPopup );
        }

        ImGui::SetItemTooltip( "%s", MKT_LOC( "assistant_panel_options" ).c_str() );

        if ( !ImGui::BeginPopup( kOptionsPopup ) ) {
            return;
        }

        // Nothing to act on until the assistant keeps chats.
        ImGui::BeginDisabled();
        ImGui::MenuItem( WithIcon( ICON_MD_ADD, MKT_LOC( "assistant_panel_new_chat" ) ).c_str() );
        ImGui::MenuItem( WithIcon( ICON_MD_DELETE_SWEEP, MKT_LOC( "assistant_panel_clear_history" ) ).c_str() );
        ImGui::EndDisabled();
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

    auto AssistantPanel::DrawPrompt( core::f32 width ) -> void {
        const core::f32 sendSize{ ImGui::GetFrameHeight() };
        imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, kPromptRounding };
        imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, kPromptPadding };

        const ImVec2 origin{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ width, ImGui::GetTextLineHeight() * kPromptLines + kPromptPadding.y * 2.0f };

        // The send button sits inside the box, so the box must let it take hover.
        ImGui::SetNextItemAllowOverlap();
        ImGui::InputTextMultiline( "##AssistantPrompt", mPrompt.data(), mPrompt.size(), size );

        // Multiline inputs have no placeholder: draw one while the prompt is empty.
        if ( mPrompt[0] == '\0' ) {
            ImGui::GetWindowDrawList()->AddText( { origin.x + kPromptPadding.x, origin.y + kPromptPadding.y },
                ImGui::GetColorU32( ImGuiCol_TextDisabled ), MKT_LOC( "assistant_panel_prompt_hint" ).c_str() );
        }

        ImGui::SetCursorScreenPos( { origin.x + size.x - sendSize - kPromptPadding.y, origin.y + size.y - sendSize - kPromptPadding.y } );

        {
            imgui::ImGuiScopedStyleVar round{ ImGuiStyleVar_FrameRounding, sendSize * 0.5f };
            imgui::ImGuiScopedStyleVar compact{ ImGuiStyleVar_FramePadding, ImVec2{} };

            // Sending is wired up together with the agents.
            ImGui::BeginDisabled();
            ImGui::Button( ICON_MD_ARROW_FORWARD "##AssistantSend", { sendSize, sendSize } );
            ImGui::EndDisabled();
        }

        if ( ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
            ImGui::SetTooltip( "%s", MKT_LOC( "assistant_panel_not_connected" ).c_str() );
        }

        ImGui::SetCursorScreenPos( { origin.x, origin.y + size.y } );
        ImGui::Dummy( {} );
    }

    auto AssistantPanel::DrawFooter() -> void {
        imgui::ImGuiScopedColor muted{ ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) };
        ImGui::TextWrapped( "%s", MKT_LOC( "assistant_panel_disclaimer" ).c_str() );
    }
}// namespace mikoto::editor
