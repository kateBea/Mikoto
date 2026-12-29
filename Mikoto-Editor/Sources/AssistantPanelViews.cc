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
#include <ctime>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <fmt/format.h>

#include <nlohmann/json.hpp>

#include <Application/AssistantAgents.hh>
#include <Application/EditorState.hh>
#include <Application/MarkdownView.hh>
#include <Application/PreviewImage.hh>

#include <Core/CVar.hh>
#include <Core/DateTime.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Layers/EditorMcp.hh>

#include <Math/Math.hh>

#include <Mcp/McpPictures.hh>

#include <Panels/AssistantPanel.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Text/LocalizationService.hh>

// How the Assistant panel looks.

namespace mikoto::editor {
    using namespace mikoto::core;
    using EntryKind = acp::ChatEntry::Kind;

    static constexpr ImVec2 kDefaultWindowSize{ 860.0f, 900.0f };

    // In font sizes.
    static constexpr f32 kSidebarWidth{ 14.5f };
    static constexpr f32 kSidebarPadding{ 0.6f };
    static constexpr f32 kRowHeight{ 2.0f };
    static constexpr f32 kRowPadding{ 0.7f };
    static constexpr f32 kRounding{ 0.35f };
    static constexpr f32 kHeaderHeight{ 3.2f };
    static constexpr f32 kPickerWidth{ 12.0f };
    static constexpr f32 kDotRadius{ 0.27f };

    static constexpr f32 kMargin{ 1.7f };
    static constexpr f32 kNarrowMargin{ 0.9f };
    static constexpr f32 kNarrowWidth{ 34.0f };
    static constexpr f32 kReadingWidth{ 58.0f }; /**< Longer lines are hard to follow. */
    static constexpr f32 kSectionSpacing{ 1.05f };

    static constexpr f32 kQuestionShare{ 0.85f };
    static constexpr ImVec2 kQuestionPadding{ 1.0f, 0.6f };
    static constexpr f32 kQuestionRounding{ 0.7f };
    static constexpr ImVec2 kCardPadding{ 1.1f, 0.8f };

    static constexpr ImVec2 kPromptPadding{ 0.9f, 0.65f };
    static constexpr f32 kPromptRounding{ 0.7f };
    static constexpr f32 kMostPromptLines{ 8.0f };
    static constexpr f32 kPromptGap{ 0.5f };
    static constexpr u32 kFramesToEnd{ 3 }; /**< Until the height of a chat that was just opened is known. */

    static constexpr f32 kLogoSize{ 5.2f };
    static constexpr f32 kTitleScale{ 1.45f };
    static constexpr f32 kIdeaHeight{ 2.6f };
    static constexpr f32 kEmptyShare{ 0.3f }; /**< Of the height, above the logo. */

    static constexpr f32 kCommandWidth{ 32.0f };
    static constexpr f32 kErrorAlpha{ 0.12f };

    static constexpr eastl::string_view kEditorTools[]{ "mikoto: ", "mcp__mikoto__", "mikoto_" };
    static constexpr cstr kAgentPopup{ "##AssistantAgents" };
    static constexpr cstr kOptionsPopup{ "##AssistantOptions" };
    static constexpr cstr kCommandPopup{ "##AssistantCommand" };
    static constexpr cstr kPicturePopup{ "##AssistantPictures" };
    static constexpr cstr kIconGap{ "  " };

    static constexpr eastl::array kIdeaKeys{ "assistant_panel_idea_passes", "assistant_panel_idea_frame", "assistant_panel_idea_memory", "assistant_panel_idea_console" };

    static auto ToView( const std::string &text ) -> eastl::string_view {
        return { text.data(), text.size() };
    }

    static auto WithIcon( const cstr icon, const eastl::string &text ) -> eastl::string {
        return eastl::string{ icon } + kIconGap + text;
    }

    static auto GetQuietColor() -> ImU32 {
        return ImGui::GetColorU32( imgui::widget::GetQuietTextColor() );
    }

    static auto GetStateColor( const acp::AgentState state ) -> ImU32 {
        switch ( state ) {
            case acp::AgentState::eReady: return imgui::GetColorU32( imgui::ThemeColor::eSuccess );
            case acp::AgentState::eFailed: return imgui::GetColorU32( imgui::ThemeColor::eError );
            case acp::AgentState::eStopped: return ImGui::GetColorU32( ImGuiCol_TextDisabled );
            default: return imgui::GetColorU32( imgui::ThemeColor::eWarning );
        }
    }

    static auto IsRunning( const acp::ChatEntry &tool ) -> bool {
        return tool.mStatus != "completed" && tool.mStatus != "failed";
    }

    // The editor's own tools go by their name; agents write the server's before it, each in its way.
    static auto GetEditorTool( const std::string &title ) -> eastl::string_view {
        const auto name{ ToView( title ) };

        for ( const auto &prefix: kEditorTools ) {
            if ( name.starts_with( prefix ) ) {
                return name.substr( prefix.size() );
            }
        }

        return {};
    }

    static auto GetLocalTime( const i64 seconds ) -> DateTime {
        return DateTime{ DateTime::kUnixEpochTicks + seconds * DateTime::kTicksPerSecond, DateTimeKind::eUtc }.ToLocalTime();
    }

    // A button in the accent of the theme, or like any other.
    struct ButtonColors {
        explicit ButtonColors( const bool isAccent )
            : mIdle{ ImGuiCol_Button, isAccent ? imgui::GetColor( imgui::ThemeColor::eAccent ) : ImGui::GetStyleColorVec4( ImGuiCol_Button ) },
              mHovered{ ImGuiCol_ButtonHovered, isAccent ? imgui::GetColor( imgui::ThemeColor::eAccent ) : ImGui::GetStyleColorVec4( ImGuiCol_ButtonHovered ) },
              mText{ ImGuiCol_Text, isAccent ? imgui::GetColor( imgui::ThemeColor::eAccentText ) : ImGui::GetStyleColorVec4( ImGuiCol_Text ) } {}

        imgui::ImGuiScopedColor mIdle;
        imgui::ImGuiScopedColor mHovered;
        imgui::ImGuiScopedColor mText;
    };

    // Text with the icon of what it does, and no background until the mouse is over it.
    static auto QuietButton( const cstr label, const ImVec2 &size = {} ) -> bool {
        const imgui::ImGuiScopedColor background{ ImGuiCol_Button, ImVec4{} };
        const imgui::ImGuiScopedStyleVar align{ ImGuiStyleVar_ButtonTextAlign, ImVec2{ 0.0f, 0.5f } };
        return ImGui::Button( label, size );
    }

    // One line of the sidebar, over its whole width.
    static auto DrawRow( const cstr id, const cstr icon, const cstr text, const bool isSelected ) -> bool {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto start{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ ImGui::GetContentRegionAvail().x, fontSize * kRowHeight };
        const bool isClicked{ ImGui::InvisibleButton( id, size ) };
        const ImVec2 end{ start.x + size.x, start.y + size.y };
        auto *draw{ ImGui::GetWindowDrawList() };

        if ( isSelected || ImGui::IsItemHovered() ) {
            draw->AddRectFilled( start, end, ImGui::GetColorU32( isSelected ? ImGuiCol_Header : ImGuiCol_FrameBg ), fontSize * kRounding );
        }

        auto x{ start.x + fontSize * kRowPadding };
        const auto y{ start.y + ( size.y - fontSize ) * 0.5f };

        if ( icon ) {
            draw->AddText( { x, y }, ImGui::GetColorU32( ImGuiCol_Text ), icon );
            x += ImGui::CalcTextSize( icon ).x + fontSize * 0.5f;
        }

        const auto right{ end.x - fontSize * kRowPadding };
        const bool isCut{ x + ImGui::CalcTextSize( text ).x > right };
        ImGui::RenderTextEllipsis( draw, { x, y }, { right, end.y }, right, text, nullptr, nullptr );

        if ( isCut ) {
            imgui::widget::TooltipText( text );
        }

        return isClicked;
    }

    // A rounded box as high as what is in it. Its look is not passed on to that. Ends with EndChild.
    static auto BeginCard( const cstr id, const ImVec4 &color ) -> bool {
        const auto fontSize{ ImGui::GetFontSize() };
        const imgui::ImGuiScopedColor background{ ImGuiCol_ChildBg, color };
        const imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_ChildRounding, fontSize * kQuestionRounding };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ fontSize * kCardPadding.x, fontSize * kCardPadding.y } };
        return ImGui::BeginChild( id, {}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding );
    }

    static auto CenterCursor( const f32 width ) -> void {
        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + glm::max( 0.0f, ( ImGui::GetContentRegionAvail().x - width ) * 0.5f ) );
    }

    // =================================================
    // The window

    auto AssistantPanel::DrawWindow() -> void {
        MKT_BEGIN_PROFILER();
        ImGui::SetNextWindowSize( kDefaultWindowSize, ImGuiCond_FirstUseEver );
        bool isOpen{};

        {
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{} };
            isOpen = imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible );
        }

        if ( !isOpen ) {
            ImGui::End();
            return;
        }

        UpdateNames();

        if ( mShowSidebar ) {
            DrawSidebar();
            ImGui::SameLine( 0.0f, 0.0f );
        }

        if ( ImGui::BeginChild( "Chat" ) ) {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, 0.0f } };
            DrawHeader();

            if ( mShowConnect ) {
                DrawConnectView();
            }
            else if ( mClient->GetEntries().empty() && mQueuedPrompt.empty() ) {
                DrawEmptyChat();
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
        const auto fontSize{ ImGui::GetFontSize() };
        const imgui::ImGuiScopedColor background{ ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_Tab ) };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ fontSize * kSidebarPadding, fontSize * kSidebarPadding } };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, fontSize * 0.3f } };

        if ( ImGui::BeginChild( "Sidebar", { fontSize * kSidebarWidth, 0.0f }, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
            DrawAgentPicker( ImGui::GetContentRegionAvail().x );

            if ( DrawRow( "##NewChat", ICON_MD_ADD, MKT_LOC( "assistant_panel_new_chat" ).c_str(), false ) ) {
                NewChat();
            }

            {
                const imgui::ImGuiScopedStyleVar field{ ImGuiStyleVar_FramePadding, ImVec2{ fontSize * kRowPadding, fontSize * ( kRowHeight - 1.0f ) * 0.5f } };
                ( void )imgui::widget::SearchFilter( "##Search", mChatFilter, MKT_LOC( "assistant_panel_search" ) );
            }

            const auto footHeight{ fontSize * kRowHeight + ImGui::GetStyle().ItemSpacing.y };

            if ( ImGui::BeginChild( "Chats", { 0.0f, -footHeight } ) ) {
                DrawChatList();
            }

            ImGui::EndChild();

            if ( DrawRow( "##Connect", ICON_MD_LINK, MKT_LOC( "assistant_panel_connect" ).c_str(), mShowConnect ) ) {
                mShowConnect = !mShowConnect;
            }
        }

        ImGui::EndChild();
    }

    // The chats by the day they began, the newest first.
    auto AssistantPanel::DrawChatList() -> void {
        static constexpr i64 kWeek{ 7 };
        static constexpr eastl::array kDayKeys{ "assistant_panel_today", "assistant_panel_yesterday", "assistant_panel_last_week", "assistant_panel_older" };

        const auto fontSize{ ImGui::GetFontSize() };
        const auto today{ GetLocalTime( std::time( nullptr ) ).GetDate() };
        const ChatFile *opened{};
        eastl::optional<usize> lastGroup{};

        for ( const auto &chat: mChats ) {
            if ( !mChatFilter.PassFilter( chat.mTitle.c_str() ) ) {
                continue;
            }

            const auto age{ ( today - GetLocalTime( chat.mTime ).GetDate() ).count() / DateTime::kTicksPerDay };
            const usize group{ age <= 0 ? 0u : age == 1 ? 1u : age <= kWeek ? 2u : 3u };

            if ( group != lastGroup ) {
                ImGui::Dummy( { 0.0f, fontSize * 0.4f } );
                ImGui::SetCursorPosX( ImGui::GetCursorPosX() + fontSize * kRowPadding );
                ImGui::TextColored( imgui::widget::GetQuietTextColor(), "%s", MKT_LOC( kDayKeys[group] ).c_str() );
                lastGroup = group;
            }

            if ( DrawRow( chat.mPath.filename().string().c_str(), nullptr, chat.mTitle.c_str(), chat.mPath == mChatPath && !mShowConnect ) ) {
                opened = MKT_ADDRESSOF( chat );
            }
        }

        if ( mChats.empty() ) {
            ImGui::Dummy( { 0.0f, fontSize * 0.4f } );
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + fontSize * kRowPadding );
            ImGui::TextColored( imgui::widget::GetQuietTextColor(), "%s", MKT_LOC( "assistant_panel_no_chats" ).c_str() );
        }

        // After the list: it is read again when the chat before is saved.
        if ( opened ) {
            OpenChat( ChatFile{ *opened } );
        }
    }

    auto AssistantPanel::DrawAgentPicker( const f32 width ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto start{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ width, fontSize * kRowHeight };
        const auto state{ mClient->GetState() };

        if ( ImGui::Button( "##Agent", size ) ) {
            ImGui::OpenPopup( kAgentPopup );
        }

        imgui::widget::TooltipText( MKT_LOC( state == acp::AgentState::eFailed ? "assistant_panel_state_failed"
                : state == acp::AgentState::eReady                             ? "assistant_panel_state_ready"
                : state == acp::AgentState::eStopped                           ? "assistant_panel_state_stopped"
                                                                               : "assistant_panel_state_working" ) );

        // The agent's state, its name and the arrow of a list.
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto y{ start.y + ( size.y - fontSize ) * 0.5f };
        const auto padding{ fontSize * kRowPadding };
        const auto arrow{ start.x + size.x - padding - ImGui::CalcTextSize( ICON_MD_EXPAND_MORE ).x };
        const auto name{ GetAgentName( GetAgentInfo( mAgent ) ) };
        const auto nameStart{ start.x + padding + fontSize * ( kDotRadius * 2.0f + 0.5f ) };
        draw->AddCircleFilled( { start.x + padding + fontSize * kDotRadius, start.y + size.y * 0.5f }, fontSize * kDotRadius, GetStateColor( state ) );
        ImGui::RenderTextEllipsis( draw, { nameStart, y }, { arrow - fontSize * 0.3f, start.y + size.y }, arrow - fontSize * 0.3f, name.c_str(), nullptr, nullptr );
        draw->AddText( { arrow, y }, ImGui::GetColorU32( ImGuiCol_Text ), ICON_MD_EXPAND_MORE );

        ImGui::SetNextWindowSizeConstraints( { fontSize * kPickerWidth, 0.0f }, { FLT_MAX, FLT_MAX } );
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, fontSize * 0.35f } };

        if ( !ImGui::BeginPopup( kAgentPopup ) ) {
            return;
        }

        for ( usize index{}; index < kAgents.size(); ++index ) {
            const auto agent{ static_cast<AssistantAgent>( index ) };

            // Another agent starts a new chat with it.
            if ( imgui::widget::MenuItem( WithIcon( kAgents[index].mIcon, GetAgentName( kAgents[index] ) ).c_str(), nullptr, agent == mAgent ) && agent != mAgent ) {
                mAgent = agent;
                mWantedOptions.clear();
                NewChat();
            }
        }

        ImGui::Separator();

        if ( imgui::widget::MenuItem( MKT_LOC( "assistant_panel_agent_command" ).c_str() ) ) {
            mOpenCommandPopup = true;
        }

        if ( imgui::widget::MenuItem( MKT_LOC( "assistant_panel_stop_agent" ).c_str(), nullptr, false, state != acp::AgentState::eStopped && state != acp::AgentState::eFailed ) ) {
            mClient->Stop();
        }

        ImGui::EndPopup();
    }

    auto AssistantPanel::DrawHeader() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto start{ ImGui::GetCursorScreenPos() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto height{ fontSize * kHeaderHeight };
        const auto buttonSize{ fontSize * kRowHeight };
        const auto inset{ ( height - buttonSize ) * 0.5f };
        auto left{ start.x + inset + buttonSize + inset };
        auto right{ start.x + width - inset - buttonSize - inset };

        ImGui::SetCursorScreenPos( { start.x + inset, start.y + inset } );

        if ( imgui::widget::ToggleIconButton( "##Sidebar", ICON_MDI_DOCK_LEFT, mShowSidebar, { buttonSize, buttonSize } ) ) {
            mShowSidebar = !mShowSidebar;
        }

        imgui::widget::TooltipText( MKT_LOC( "assistant_panel_toggle_sidebar" ) );

        // Without the sidebar, the agent is chosen here.
        if ( !mShowSidebar ) {
            const auto pickerWidth{ glm::min( fontSize * kPickerWidth, width * 0.45f ) };
            ImGui::SetCursorScreenPos( { left, start.y + inset } );
            DrawAgentPicker( pickerWidth );
            left += pickerWidth + inset;
        }

        // In the middle of the whole, or of the room between the buttons where that is too little.
        const auto title{ mShowConnect ? std::string{ MKT_LOC( "assistant_panel_connect" ).c_str() } : GetChatTitle() };
        auto *strong{ imgui::ImGuiService::Get()->GetStrongFont() };

        {
            const imgui::ImGuiScopedTextFont font{ strong, ImGui::GetStyle().FontSizeBase };
            const auto titleWidth{ ImGui::CalcTextSize( title.c_str() ).x };
            const auto centered{ start.x + ( width - titleWidth ) * 0.5f };
            const auto x{ centered >= left && centered + titleWidth <= right ? centered : left };
            ImGui::RenderTextEllipsis( ImGui::GetWindowDrawList(), { x, start.y + ( height - fontSize ) * 0.5f }, { right, start.y + height }, right, title.c_str(), nullptr, nullptr );
        }

        ImGui::SetCursorScreenPos( { start.x + width - inset - buttonSize, start.y + inset } );

        {
            const imgui::ImGuiScopedColor background{ ImGuiCol_Button, ImVec4{} };

            if ( imgui::widget::IconButton( "##More", ICON_MD_MORE_VERT, { buttonSize, buttonSize } ) ) {
                ImGui::OpenPopup( kOptionsPopup );
            }
        }

        imgui::widget::TooltipText( MKT_LOC( "assistant_panel_options" ) );
        DrawOptionsMenu();
        ImGui::GetWindowDrawList()->AddLine( { start.x, start.y + height }, { start.x + width, start.y + height }, ImGui::GetColorU32( ImGuiCol_Separator ) );
        ImGui::SetCursorScreenPos( start );
        ImGui::Dummy( { width, height + 1.0f } );
    }

    auto AssistantPanel::DrawOptionsMenu() -> void {
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, ImGui::GetFontSize() * 0.35f } };

        if ( !ImGui::BeginPopup( kOptionsPopup ) ) {
            return;
        }

        if ( imgui::widget::MenuItem( MKT_LOC( "assistant_panel_new_chat" ).c_str() ) ) {
            NewChat();
        }

        if ( imgui::widget::MenuItem( MKT_LOC( "assistant_panel_connect" ).c_str(), nullptr, mShowConnect ) ) {
            mShowConnect = !mShowConnect;
        }

        ImGui::Separator();

        if ( imgui::widget::MenuItem( MKT_LOC( "assistant_panel_clear_history" ).c_str(), nullptr, false, !mChats.empty() ) ) {
            ClearHistory();
        }

        ImGui::EndPopup();
    }

    auto AssistantPanel::DrawCommandPopup() -> void {
        if ( eastl::exchange( mOpenCommandPopup, false ) ) {
            const auto command{ GetCommand( mAgent ) };
            mCommand.fill( '\0' );
            eastl::copy_n( command.data(), glm::min( command.size(), mCommand.size() - 1 ), mCommand.data() );
            ImGui::OpenPopup( kCommandPopup );
        }

        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ ImGui::GetFontSize(), ImGui::GetFontSize() } };

        if ( !ImGui::BeginPopup( kCommandPopup ) ) {
            return;
        }

        ImGui::TextUnformatted( WithIcon( GetAgentInfo( mAgent ).mIcon, GetAgentName( GetAgentInfo( mAgent ) ) ).c_str() );
        ImGui::TextDisabled( "%s", MKT_LOC( "assistant_panel_agent_command_help" ).c_str() );
        ImGui::SetNextItemWidth( ImGui::GetFontSize() * kCommandWidth );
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

    auto AssistantPanel::DrawEmptyChat() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto room{ ImGui::GetContentRegionAvail() };
        const auto margin{ fontSize * ( room.x < fontSize * kNarrowWidth ? kNarrowMargin : kMargin ) };
        const auto width{ glm::max( 1.0f, glm::min( room.x - margin * 2.0f, fontSize * kReadingWidth ) ) };
        const auto noteHeight{ fontSize * 2.6f };

        if ( ImGui::BeginChild( "Empty", { 0.0f, -noteHeight } ) ) {
            if ( !mIsLogoLoaded ) {
                mIsLogoLoaded = true;
                auto &system{ renderer::RenderSystem::Get() };

                if ( const auto path{ CVarRegistry::Get()->GetValue<eastl::string>( "visual.assistant_logo" ) }; !path.empty() ) {
                    mLogo = LoadPreviewTexture( system->GetGpuDevice(), filesystem::Path{ path }, "Assistant logo" );
                }
            }

            ImGui::Dummy( { 0.0f, room.y * kEmptyShare } );
            const auto logoSize{ fontSize * kLogoSize };
            CenterCursor( logoSize );
            imgui::widget::Image( mLogo, { logoSize, logoSize } );
            ImGui::Dummy( { 0.0f, fontSize * 0.7f } );

            {
                const imgui::ImGuiScopedTextFont title{ imgui::ImGuiService::Get()->GetStrongFont(), ImGui::GetStyle().FontSizeBase * kTitleScale };
                const auto &name{ MKT_LOC( "assistant_panel_name" ) };
                CenterCursor( ImGui::CalcTextSize( name.c_str() ).x );
                ImGui::TextUnformatted( name.c_str() );
            }

            ImGui::Dummy( { 0.0f, fontSize * 1.5f } );
            CenterCursor( width );
            const auto left{ ImGui::GetCursorPosX() };
            DrawPrompt( width );
            ImGui::Dummy( { 0.0f, fontSize * 0.8f } );

            // Questions to begin with: they go into the field, where they can be changed.
            for ( const auto *key: kIdeaKeys ) {
                const auto &idea{ MKT_LOC( key ) };
                const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ fontSize * kPromptPadding.x, 0.0f } };
                ImGui::SetCursorPosX( left );

                if ( QuietButton( WithIcon( ICON_MD_ARROW_FORWARD, idea ).c_str(), { width, fontSize * kIdeaHeight } ) ) {
                    mPrompt.fill( '\0' );
                    eastl::copy_n( idea.data(), glm::min( idea.size(), mPrompt.size() - 1 ), mPrompt.data() );
                    mFocusesPrompt = true;
                }
            }
        }

        ImGui::EndChild();
        const auto &note{ MKT_LOC( "assistant_panel_note" ) };
        const imgui::ImGuiScopedColor quiet{ ImGuiCol_Text, imgui::widget::GetQuietTextColor() };
        CenterCursor( glm::min( ImGui::CalcTextSize( note.c_str() ).x, width ) );
        ImGui::PushTextWrapPos( ImGui::GetCursorPosX() + width );
        ImGui::TextUnformatted( note.c_str() );
        ImGui::PopTextWrapPos();
    }

    // =================================================
    // The conversation

    auto AssistantPanel::DrawConversation() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto room{ ImGui::GetContentRegionAvail() };
        const auto margin{ fontSize * ( room.x < fontSize * kNarrowWidth ? kNarrowMargin : kMargin ) };
        const auto scrollbar{ ImGui::GetStyle().ScrollbarSize };
        const auto width{ glm::max( 1.0f, glm::min( room.x - margin * 2.0f - scrollbar, fontSize * kReadingWidth ) ) };
        const auto promptHeight{ GetPromptHeight( width ) };
        const auto *permission{ mClient->GetPermission() };
        const auto state{ mClient->GetState() };

        if ( ImGui::BeginChild( "Conversation", { 0.0f, -( promptHeight + margin * 0.8f + fontSize * kPromptGap ) } ) ) {
            const auto sections{ GetSections() };

            // Follow new output, unless the user scrolled up to read.
            const bool isAtBottom{ ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - fontSize };

            if ( mHeightsWidth != width ) {
                mHeightsWidth = width;
                mHeights.clear();
            }

            mHeights.resize( sections.size() );
            ImGui::SetCursorPosX( glm::max( 0.0f, ( room.x - scrollbar - width ) * 0.5f ) );
            ImGui::BeginChild( "Text", { width, 0.0f }, ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoScrollbar );
            ImGui::Dummy( { 0.0f, fontSize * kSectionSpacing } );
            const auto clip{ ImGui::GetCurrentWindow()->ClipRect };

            for ( usize index{}; index < sections.size(); ++index ) {
                const auto top{ ImGui::GetCursorScreenPos().y };
                const bool isLast{ index + 1 == sections.size() };

                // What is out of sight stays as it was. The last one may still grow.
                if ( !isLast && mHeights[index] > 0.0f && ( top > clip.Max.y || top + mHeights[index] < clip.Min.y ) ) {
                    ImGui::Dummy( { width, mHeights[index] } );
                    continue;
                }

                ImGui::PushID( static_cast<i32>( index ) );
                ImGui::BeginGroup();
                DrawSection( sections[index], isLast );
                ImGui::Dummy( { 0.0f, fontSize * kSectionSpacing } );
                ImGui::EndGroup();
                ImGui::PopID();
                mHeights[index] = ImGui::GetCursorScreenPos().y - top;
            }

            if ( !mQueuedPrompt.empty() ) {
                DrawQuestion( { .mText = mQueuedPrompt } );
                ImGui::Dummy( { 0.0f, fontSize * kSectionSpacing } );
            }

            if ( permission ) {
                DrawPermission( *permission );
                ImGui::Dummy( { 0.0f, fontSize * kSectionSpacing } );
            }
            else if ( state == acp::AgentState::eStarting ) {
                const auto name{ GetAgentName( GetAgentInfo( mAgent ) ) };
                DrawProgress( string::Format( fmt::runtime( MKT_LOC( "assistant_panel_starting" ).c_str() ), name ) );
            }
            else if ( state == acp::AgentState::eWorking && mClient->GetEntries().back().mKind != EntryKind::eAgent && mClient->GetEntries().back().mKind != EntryKind::eTool ) {
                DrawProgress( MKT_LOC( "assistant_panel_state_working" ) );
            }

            ImGui::EndChild();
            const auto count{ mClient->GetEntries().size() };

            if ( count != mShownEntries ) {
                mShownEntries = count;
                mFramesToEnd = kFramesToEnd;
            }

            if ( mFramesToEnd > 0 || ( isAtBottom && state == acp::AgentState::eWorking ) ) {
                ImGui::SetScrollHereY( 1.0f );
                mFramesToEnd -= mFramesToEnd > 0 ? 1 : 0;
            }
        }

        ImGui::EndChild();
        ImGui::Dummy( { 0.0f, fontSize * kPromptGap } );
        ImGui::SetCursorPosX( glm::max( 0.0f, ( room.x - scrollbar - width ) * 0.5f ) );
        DrawPrompt( width );
    }

    auto AssistantPanel::DrawSection( const Section &section, const bool isLast ) -> void {
        const auto entries{ mClient->GetEntries() };
        const auto &entry{ entries[section.mFirst] };

        if ( entry.mKind == EntryKind::eTool ) {
            DrawTools( section, isLast && mClient->GetPermission() );
            return;
        }

        DrawEntry( entry );

        // The end of an answer: the next thing said is the user's, or nothing is being worked on.
        const auto next{ section.mFirst + section.mCount };
        const bool isEnd{ next == entries.size() ? mClient->GetState() != acp::AgentState::eWorking : entries[next].mKind == EntryKind::eUser };

        if ( entry.mKind == EntryKind::eAgent && isEnd ) {
            DrawAnswerEnd( section );
        }
    }

    // The user's words, on the right and as wide as they need.
    auto AssistantPanel::DrawQuestion( const acp::ChatEntry &entry ) const -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto room{ ImGui::GetContentRegionAvail().x };
        const ImVec2 padding{ fontSize * kQuestionPadding.x, fontSize * kQuestionPadding.y };
        const auto wrap{ room * kQuestionShare - padding.x * 2.0f };
        const auto textSize{ ImGui::CalcTextSize( entry.mText.c_str(), nullptr, false, wrap ) };
        const ImVec2 size{ textSize.x + padding.x * 2.0f, textSize.y + padding.y * 2.0f };
        const auto start{ ImGui::GetCursorScreenPos() };
        const ImVec2 minimum{ start.x + room - size.x, start.y };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( minimum, { minimum.x + size.x, minimum.y + size.y }, ImGui::GetColorU32( ImGuiCol_Button ), fontSize * kQuestionRounding );
        draw->AddText( ImGui::GetFont(), fontSize, { minimum.x + padding.x, minimum.y + padding.y }, ImGui::GetColorU32( ImGuiCol_Text ), entry.mText.c_str(), nullptr, wrap + 1.0f );
        ImGui::Dummy( { room, size.y } );
    }

    auto AssistantPanel::DrawEntry( const acp::ChatEntry &entry ) -> void {
        const markdown::TargetFinder finder{ [this]( const eastl::string_view name ) { return FindTarget( name ); } };

        switch ( entry.mKind ) {
            case EntryKind::eUser:
                DrawQuestion( entry );
                break;
            case EntryKind::eAgent:
                markdown::Draw( ToView( entry.mText ), finder );
                break;
            case EntryKind::eThought: {
                const imgui::ImGuiScopedColor quiet{ ImGuiCol_Text, imgui::widget::GetQuietTextColor() };

                if ( ImGui::TreeNodeEx( "Thought", ImGuiTreeNodeFlags_SpanAvailWidth, "%s", MKT_LOC( "assistant_panel_thinking" ).c_str() ) ) {
                    markdown::Draw( ToView( entry.mText ), finder );
                    ImGui::TreePop();
                }

                break;
            }
            case EntryKind::ePlan:
                imgui::widget::StrongText( MKT_LOC( "assistant_panel_plan" ).c_str() );
                ImGui::Dummy( { 0.0f, ImGui::GetFontSize() * 0.4f } );
                markdown::Draw( ToView( entry.mText ), finder );
                break;
            case EntryKind::eError: {
                const auto color{ imgui::GetColor( imgui::ThemeColor::eError ) };

                if ( BeginCard( "Error", { color.x, color.y, color.z, kErrorAlpha } ) ) {
                    ImGui::PushTextWrapPos( 0.0f );
                    ImGui::TextUnformatted( entry.mText.data(), entry.mText.data() + entry.mText.size() );
                    ImGui::PopTextWrapPos();
                }

                ImGui::EndChild();
                break;
            }
            default: {
                const imgui::ImGuiScopedColor quiet{ ImGuiCol_Text, imgui::widget::GetQuietTextColor() };
                ImGui::TextWrapped( "%s", entry.mText.c_str() );
                break;
            }
        }
    }

    auto AssistantPanel::FindTool( const std::string &title ) const -> const mcp::Tool * {
        const auto name{ GetEditorTool( title ) };
        return mMcp && !name.empty() ? mMcp->GetCatalog().FindTool( { name.data(), name.size() } ) : nullptr;
    }

    auto AssistantPanel::GetToolTitle( const std::string &title ) const -> std::string {
        const auto *tool{ FindTool( title ) };
        return tool ? std::string{ tool->mTitle.data(), tool->mTitle.size() } : title;
    }

    // Tool calls in a row are one quiet line, which opens to show what each looked at.
    auto AssistantPanel::DrawTools( const Section &section, const bool isWaiting ) -> void {
        const auto tools{ mClient->GetEntries().subspan( section.mFirst, section.mCount ) };
        const auto fontSize{ ImGui::GetFontSize() };
        const bool isWorking{ mClient->GetState() == acp::AgentState::eWorking && eastl::any_of( tools.begin(), tools.end(), IsRunning ) };
        const bool hasFailed{ eastl::any_of( tools.begin(), tools.end(), []( const acp::ChatEntry &tool ) { return tool.mStatus == "failed"; } ) };
        const bool onlyReads{ eastl::all_of( tools.begin(), tools.end(), [&]( const acp::ChatEntry &entry ) {
            const auto *tool{ FindTool( entry.mText ) };
            return tool && tool->mAccess == mcp::ToolAccess::eRead;
        } ) };

        const auto *key{ isWaiting ? "assistant_panel_waiting"
            : isWorking            ? "assistant_panel_state_working"
            : tools.size() == 1    ? ( onlyReads ? "assistant_panel_read_one" : "assistant_panel_did_one" )
                                   : ( onlyReads ? "assistant_panel_read" : "assistant_panel_did" ) };
        const auto text{ string::Format( fmt::runtime( MKT_LOC( key ).c_str() ), tools.size() ) };
        const auto *icon{ isWaiting || isWorking ? ICON_MD_MORE_HORIZ : hasFailed ? ICON_MD_CLOSE : ICON_MD_CHECK };
        const auto iconColor{ imgui::GetColorU32( isWaiting || isWorking ? imgui::ThemeColor::eWarning : hasFailed ? imgui::ThemeColor::eError : imgui::ThemeColor::eSuccess ) };

        auto *storage{ ImGui::GetStateStorage() };
        const auto openId{ ImGui::GetID( "Open" ) };
        bool isOpen{ storage->GetBool( openId ) };

        const auto start{ ImGui::GetCursorScreenPos() };
        const auto iconWidth{ ImGui::CalcTextSize( ICON_MD_CHECK ).x + fontSize * 0.5f };
        const auto textWidth{ ImGui::CalcTextSize( text.c_str() ).x + fontSize * 0.4f };
        const auto *arrow{ isOpen ? ICON_MD_EXPAND_MORE : ICON_MD_CHEVRON_RIGHT };

        if ( ImGui::InvisibleButton( "##Steps", { iconWidth + textWidth + fontSize, fontSize * 1.4f } ) ) {
            isOpen = !isOpen;
            storage->SetBool( openId, isOpen );
        }

        const auto y{ start.y + fontSize * 0.2f };
        const auto color{ ImGui::IsItemHovered() ? ImGui::GetColorU32( ImGuiCol_Text ) : GetQuietColor() };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddText( { start.x, y }, iconColor, icon );
        draw->AddText( { start.x + iconWidth, y }, color, text.c_str() );
        draw->AddText( { start.x + iconWidth + textWidth, y }, color, arrow );

        if ( !isOpen ) {
            return;
        }

        // The steps, along a thin line.
        const auto indent{ iconWidth };
        const auto top{ ImGui::GetCursorScreenPos().y + fontSize * 0.2f };
        ImGui::Dummy( { 0.0f, fontSize * 0.2f } );
        ImGui::Indent( indent );

        for ( usize index{}; index < tools.size(); ++index ) {
            const auto &entry{ tools[index] };
            const auto name{ GetToolTitle( entry.mText ) };
            const auto rowStart{ ImGui::GetCursorScreenPos() };
            const auto width{ ImGui::GetContentRegionAvail().x };
            ImGui::PushID( static_cast<i32>( index ) );

            const auto detailId{ ImGui::GetID( "Detail" ) };
            bool showsDetail{ storage->GetBool( detailId ) };

            if ( ImGui::InvisibleButton( "##Step", { width, fontSize * 1.6f } ) ) {
                showsDetail = !showsDetail;
                storage->SetBool( detailId, showsDetail );
            }

            if ( ImGui::IsItemHovered() ) {
                draw->AddRectFilled( { rowStart.x - fontSize * 0.3f, rowStart.y }, { rowStart.x + width, rowStart.y + fontSize * 1.6f }, ImGui::GetColorU32( ImGuiCol_Button, 0.4f ), fontSize * kRounding );
            }

            const auto rowY{ rowStart.y + fontSize * 0.3f };
            const auto right{ rowStart.x + width };
            const auto inputX{ rowStart.x + ImGui::CalcTextSize( name.c_str() ).x + fontSize * 0.7f };
            const auto nameColor{ entry.mStatus == "failed" ? imgui::GetColorU32( imgui::ThemeColor::eError ) : ImGui::GetColorU32( ImGuiCol_Text ) };

            {
                const imgui::ImGuiScopedColor scoped{ ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4( nameColor ) };
                ImGui::RenderTextEllipsis( draw, { rowStart.x, rowY }, { right, rowY + fontSize * 1.3f }, right, name.c_str(), nullptr, nullptr );
            }

            if ( inputX < right ) {
                const imgui::ImGuiScopedColor scoped{ ImGuiCol_Text, imgui::widget::GetQuietTextColor() };
                ImGui::RenderTextEllipsis( draw, { inputX, rowY }, { right, rowY + fontSize * 1.3f }, right, entry.mInput.c_str(), nullptr, nullptr );
            }

            if ( showsDetail ) {
                markdown::DrawCode( entry.mDetail.empty() ? eastl::string_view{ "-" } : ToView( entry.mDetail ) );
                ImGui::Dummy( { 0.0f, fontSize * 0.3f } );
            }

            ImGui::PopID();
        }

        ImGui::Unindent( indent );
        const auto lineX{ start.x + ImGui::CalcTextSize( ICON_MD_CHECK ).x * 0.5f };
        draw->AddLine( { lineX, top }, { lineX, ImGui::GetCursorScreenPos().y - fontSize * 0.2f }, imgui::GetColorU32( imgui::ThemeColor::eTreeGuide ) );
    }

    auto AssistantPanel::DrawAnswerEnd( const Section &section ) -> void {
        const auto entries{ mClient->GetEntries() };
        const auto fontSize{ ImGui::GetFontSize() };
        const auto size{ fontSize * 1.8f };
        const auto start{ ImGui::GetCursorScreenPos() };
        ImGui::SetCursorScreenPos( { start.x - ( size - ImGui::CalcTextSize( ICON_MD_CONTENT_COPY ).x ) * 0.5f, start.y + fontSize * 0.5f } );

        {
            const imgui::ImGuiScopedColor background{ ImGuiCol_Button, ImVec4{} };

            if ( imgui::widget::IconButton( "##Copy", ICON_MD_CONTENT_COPY, { size, size } ) ) {
                // All that was said since the question.
                auto first{ section.mFirst };

                while ( first > 0 && entries[first - 1].mKind != EntryKind::eUser ) {
                    --first;
                }

                std::string text{};

                for ( auto index{ first }; index <= section.mFirst; ++index ) {
                    if ( entries[index].mKind == EntryKind::eAgent ) {
                        text += text.empty() ? "" : "\n\n";
                        text += entries[index].mText;
                    }
                }

                ImGui::SetClipboardText( text.c_str() );
            }
        }

        imgui::widget::TooltipText( MKT_LOC( "assistant_panel_copy_answer" ) );

        if ( const auto time{ entries[section.mFirst].mTime }; time > 0 ) {
            const auto local{ GetLocalTime( time ) };
            const auto clock{ string::Format( "{:02}:{:02}", local.GetHour(), local.GetMinute() ) };
            ImGui::GetWindowDrawList()->AddText( { start.x + size, start.y + fontSize * 0.5f + ( size - fontSize ) * 0.5f }, GetQuietColor(), clock.c_str() );
        }
    }

    auto AssistantPanel::DrawPermission( const acp::PermissionRequest &request ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        // Copied: answering removes the request the reference points into.
        const auto options{ request.mOptions };
        std::string answer{};

        if ( BeginCard( "Permission", ImGui::GetStyleColorVec4( ImGuiCol_TableHeaderBg ) ) ) {
            imgui::widget::StrongText( MKT_LOC( "assistant_panel_permission" ).c_str() );
            ImGui::Dummy( { 0.0f, fontSize * 0.35f } );
            ImGui::TextWrapped( "%s", GetToolTitle( request.mTitle ).c_str() );

            if ( !request.mDetail.empty() ) {
                ImGui::Dummy( { 0.0f, fontSize * 0.5f } );
                markdown::DrawCode( ToView( request.mDetail ) );
            }

            ImGui::Dummy( { 0.0f, fontSize * 0.8f } );
            const auto right{ ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x };
            const auto height{ fontSize * 2.1f };
            bool isFirst{ true };

            // Allowing it this once stands out.
            const auto main{ eastl::find_if( options.begin(), options.end(), []( const acp::PermissionOption &option ) { return option.mKind == "allow_once"; } ) };

            for ( const auto &option: options ) {
                const auto width{ ImGui::CalcTextSize( option.mName.c_str() ).x + fontSize * 2.0f };

                if ( !isFirst ) {
                    ImGui::SameLine();

                    // On to the next line where the buttons don't fit.
                    if ( ImGui::GetCursorScreenPos().x + width > right ) {
                        ImGui::NewLine();
                        ImGui::Dummy( { 0.0f, fontSize * 0.4f } );
                    }
                }

                const ButtonColors colors{ main != options.end() && main->mId == option.mId };
                ImGui::PushID( option.mId.c_str() );

                if ( ImGui::Button( option.mName.c_str(), { width, height } ) ) {
                    answer = option.mId;
                }

                ImGui::PopID();
                isFirst = false;
            }
        }

        ImGui::EndChild();

        if ( !answer.empty() ) {
            mClient->AnswerPermission( answer );
        }
    }

    auto AssistantPanel::DrawProgress( const eastl::string_view text ) const -> void {
        ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eWarning ), "%s", ICON_MD_MORE_HORIZ );
        ImGui::SameLine( 0.0f, ImGui::GetFontSize() * 0.5f );
        ImGui::TextColored( imgui::widget::GetQuietTextColor(), "%.*s", static_cast<i32>( text.size() ), text.data() );
        ImGui::Dummy( { 0.0f, ImGui::GetFontSize() * kSectionSpacing } );
    }

    auto AssistantPanel::FindTarget( const eastl::string_view name ) const -> eastl::optional<markdown::Target> {
        // Files are named with their line, and at times with their folder.
        static constexpr eastl::array<eastl::string_view, 6> kSourceTypes{ ".cc", ".hh", ".slang", ".cs", ".lua", ".cpp" };

        const auto colon{ name.find( ':', 2 ) };
        const auto file{ name.substr( 0, colon ) };
        const bool isSource{ eastl::any_of( kSourceTypes.begin(), kSourceTypes.end(), [&]( const eastl::string_view type ) { return file.ends_with( type ); } ) };
        const auto slash{ file.find_last_of( "/\\" ) };
        const eastl::string key{ isSource ? file.substr( slash == eastl::string_view::npos ? 0 : slash + 1 ) : name };
        const auto known{ mNames.find( key ) };

        if ( known == mNames.end() || !mState ) {
            return eastl::nullopt;
        }

        const auto &place{ known->second.mPlace };

        if ( known->second.mKind == KnownName::Kind::eFile ) {
            const filesystem::Path path{ place };

            // Only where the engine was built can its sources be opened.
            return path.IsFile() ? eastl::optional{ markdown::Target{
                .mIcon = ICON_MD_CODE,
                .mOpen = [path, editor = mState->mExternalEditor] { ( void )filesystem::OpenInTextEditor( path, editor ); },
            } } : eastl::nullopt;
        }

        return markdown::Target{
            .mIcon = known->second.mKind == KnownName::Kind::ePass ? ICON_MD_ACCOUNT_TREE : ICON_MD_IMAGE,
            .mOpen = [this, place] {
                if ( mState->mCommands.mShowPass ) {
                    mState->mCommands.mShowPass( place );
                }
            },
        };
    }

    // =================================================
    // The input

    auto AssistantPanel::GetPromptLineCount( const f32 width ) const -> f32 {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto wrap{ width - fontSize * kPromptPadding.x * 2.0f - ImGui::GetStyle().ScrollbarSize };
        const auto height{ ImGui::CalcTextSize( mPrompt.data(), nullptr, false, glm::max( wrap, 1.0f ) ).y };

        // A line that was only just begun has no height yet.
        const eastl::string_view text{ mPrompt.data() };
        const auto lines{ glm::round( height / ImGui::GetTextLineHeight() ) + ( text.ends_with( '\n' ) ? 1.0f : 0.0f ) };
        return glm::clamp( lines, 1.0f, kMostPromptLines );
    }

    auto AssistantPanel::GetPromptHeight( const f32 width ) const -> f32 {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto pictures{ mPictures.empty() && mCapturePath.empty() ? 0.0f : fontSize * 2.4f };
        return pictures + GetPromptLineCount( width ) * ImGui::GetTextLineHeight() + fontSize * ( kPromptPadding.y * 2.0f + 2.8f );
    }

    auto AssistantPanel::DrawPrompt( const f32 width ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const ImVec2 padding{ fontSize * kPromptPadding.x, fontSize * kPromptPadding.y };
        const auto start{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ width, GetPromptHeight( width ) };
        const ImVec2 end{ start.x + size.x, start.y + size.y };
        const auto state{ mClient->GetState() };
        const bool isWorking{ state == acp::AgentState::eWorking };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( start, end, ImGui::GetColorU32( ImGuiCol_FrameBg ), fontSize * kPromptRounding );
        draw->AddRect( start, end, ImGui::GetColorU32( ImGuiCol_Button ), fontSize * kPromptRounding );

        auto y{ start.y + padding.y };

        if ( !mPictures.empty() || !mCapturePath.empty() ) {
            ImGui::SetCursorScreenPos( { start.x + padding.x, y } );
            DrawPictures();
            y += fontSize * 2.4f;
        }

        // The text. Enter sends; Ctrl+Enter starts a new line.
        const auto textHeight{ GetPromptLineCount( width ) * ImGui::GetTextLineHeight() };
        bool isEntered{};
        ImGui::SetCursorScreenPos( { start.x + padding.x, y } );

        {
            const ImVec4 clear{};
            const imgui::ImGuiScopedColor frame{ ImGuiCol_FrameBg, clear };
            const imgui::ImGuiScopedColor hovered{ ImGuiCol_FrameBgHovered, clear };
            const imgui::ImGuiScopedColor active{ ImGuiCol_FrameBgActive, clear };
            const imgui::ImGuiScopedColor border{ ImGuiCol_Border, clear };
            const imgui::ImGuiScopedStyleVar framePadding{ ImGuiStyleVar_FramePadding, ImVec2{} };

            if ( eastl::exchange( mFocusesPrompt, false ) ) {
                ImGui::SetKeyboardFocusHere();
            }

            isEntered = ImGui::InputTextMultiline( "##Prompt", mPrompt.data(), mPrompt.size(), { width - padding.x * 2.0f, textHeight + 2.0f },
                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine | ImGuiInputTextFlags_WordWrap );
        }

        // Whoever begins to type will need the agent: until the text is written it may be ready, and its choices show.
        if ( ImGui::IsItemActivated() && state == acp::AgentState::eStopped && !GetCommand( mAgent ).empty() ) {
            ( void )StartAgent();
        }

        // Sending ends the edit: the field takes the keyboard back for the next message.
        mFocusesPrompt |= isEntered;

        if ( mPrompt[0] == '\0' ) {
            const bool isFirst{ mClient->GetEntries().empty() };
            draw->AddText( { start.x + padding.x, y }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), MKT_LOC( isFirst ? "assistant_panel_prompt_hint" : "assistant_panel_prompt_next" ).c_str() );
        }

        // Below it, what goes with the message and how it is worked on.
        const auto buttonSize{ fontSize * 2.0f };
        ImGui::SetCursorScreenPos( { start.x + padding.x - fontSize * 0.35f, end.y - padding.y - buttonSize + fontSize * 0.15f } );
        DrawChoices();

        const bool canSend{ mPrompt[0] != '\0' && mQueuedPrompt.empty() };
        ImGui::SetCursorScreenPos( { end.x - buttonSize - padding.y, end.y - padding.y - buttonSize + fontSize * 0.15f } );
        bool isClicked{};

        {
            // It has the accent while it does something. While the agent works, it stops it.
            const ButtonColors colors{ isWorking || canSend };
            const imgui::ImGuiScopedStyleVar round{ ImGuiStyleVar_FrameRounding, buttonSize * 0.5f };
            isClicked = imgui::widget::IconButton( "##Send", isWorking ? ICON_MD_STOP : ICON_MD_ARROW_UPWARD, { buttonSize, buttonSize } );
        }

        imgui::widget::TooltipText( MKT_LOC( isWorking ? "assistant_panel_stop_turn" : "assistant_panel_send" ) );

        if ( isClicked && isWorking ) {
            mClient->Cancel();
        }
        else if ( ( isClicked || isEntered ) && !isWorking && canSend ) {
            Send();
        }

        ImGui::SetCursorScreenPos( start );
        ImGui::Dummy( size );
    }

    // The pictures that go with the message.
    auto AssistantPanel::DrawPictures() -> void {
        eastl::optional<usize> removed{};

        for ( usize index{}; index < mPictures.size(); ++index ) {
            ImGui::PushID( static_cast<i32>( index ) );

            if ( ImGui::Button( ( WithIcon( ICON_MD_IMAGE, mPictures[index].mName ) + kIconGap + ICON_MD_CLOSE ).c_str() ) ) {
                removed = index;
            }

            imgui::widget::TooltipText( MKT_LOC( "assistant_panel_picture_remove" ) );
            ImGui::PopID();
            ImGui::SameLine();
        }

        if ( !mCapturePath.empty() ) {
            ImGui::BeginDisabled();
            ImGui::Button( WithIcon( ICON_MD_IMAGE, MKT_LOC( "assistant_panel_picture_view" ) + "…" ).c_str() );
            ImGui::EndDisabled();
        }

        if ( removed ) {
            mPictures.erase( mPictures.begin() + *removed );
        }
    }

    auto AssistantPanel::DrawPictureMenu() -> void {
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, ImGui::GetFontSize() * 0.35f } };

        if ( !ImGui::BeginPopup( kPicturePopup ) ) {
            return;
        }

        if ( imgui::widget::MenuItem( MKT_LOC( "assistant_panel_picture_view" ).c_str(), nullptr, false, mCapturePath.empty() ) ) {
            mCapturePath = mcp::MakeCapturePath();
            mCaptureTime = ImGui::GetTime();
        }

        if ( imgui::widget::MenuItem( MKT_LOC( "assistant_panel_picture_file" ).c_str() ) ) {
            AttachFile();
        }

        ImGui::EndPopup();
    }

    // A picture, and whatever the agent lets the user choose.
    auto AssistantPanel::DrawChoices() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto buttonSize{ fontSize * 2.0f };
        const auto right{ ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ fontSize * 0.1f, 0.0f } };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ fontSize * 0.5f, 0.0f } };
        const bool isOpen{ mClient->GetState() == acp::AgentState::eReady || mClient->GetState() == acp::AgentState::eWorking };

        {
            // Until a session is open nobody knows: then it is tried.
            const bool canSee{ !isOpen || mClient->CanSeePictures() };
            const imgui::ImGuiScopedColor background{ ImGuiCol_Button, ImVec4{} };
            ImGui::BeginDisabled( !canSee );

            if ( imgui::widget::IconButton( "##Picture", ICON_MD_IMAGE, { buttonSize, buttonSize } ) ) {
                ImGui::OpenPopup( kPicturePopup );
            }

            ImGui::EndDisabled();
            imgui::widget::TooltipText( MKT_LOC( canSee ? "assistant_panel_picture" : "assistant_panel_picture_none" ) );
        }

        DrawPictureMenu();
        eastl::string changed{};
        eastl::string value{};

        for ( const auto &option: mClient->GetOptions() ) {
            const auto current{ eastl::find_if( option.mChoices.begin(), option.mChoices.end(), [&]( const auto &choice ) { return choice.mValue == option.mValue; } ) };

            if ( option.mChoices.size() < 2 || current == option.mChoices.end() ) {
                continue;
            }

            const auto label{ fmt::format( "{} {}", current->mName, ICON_MD_EXPAND_MORE ) };
            ImGui::SameLine();

            // Those without room are left out; the send button stays free.
            if ( ImGui::GetCursorScreenPos().x + ImGui::CalcTextSize( label.c_str() ).x + fontSize * 3.6f > right ) {
                ImGui::NewLine();
                break;
            }

            ImGui::PushID( option.mId.c_str() );

            if ( QuietButton( label.c_str(), { 0.0f, buttonSize } ) ) {
                ImGui::OpenPopup( "Choices" );
            }

            imgui::widget::TooltipText( ToView( option.mHelp.empty() ? option.mName : option.mHelp ) );

            {
                const imgui::ImGuiScopedStyleVar rows{ ImGuiStyleVar_ItemSpacing, ImVec2{ fontSize * 0.5f, fontSize * 0.35f } };

                if ( ImGui::BeginPopup( "Choices" ) ) {
                    for ( const auto &choice: option.mChoices ) {
                        if ( imgui::widget::MenuItem( choice.mName.c_str(), nullptr, choice.mValue == option.mValue ) ) {
                            changed.assign( option.mId.data(), option.mId.size() );
                            value.assign( choice.mValue.data(), choice.mValue.size() );
                        }

                        if ( !choice.mHelp.empty() ) {
                            imgui::widget::TooltipText( ToView( choice.mHelp ) );
                        }
                    }

                    ImGui::EndPopup();
                }
            }

            ImGui::PopID();
        }

        // After the loop: the agent's answer replaces the list.
        if ( !changed.empty() ) {
            const std::string id{ changed.data(), changed.size() };
            const std::string wanted{ value.data(), value.size() };
            mWantedOptions[id] = wanted;
            mClient->SetOption( id, wanted );
        }
    }

    // =================================================
    // Other agents

    auto AssistantPanel::DrawConnectView() -> void {
        if ( !mMcp ) {
            return;
        }

        const auto margin{ ImGui::GetFontSize() * kNarrowMargin };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ margin, margin } };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, ImGui::GetFontSize() * 0.4f } };
        ImGui::BeginChild( "Connect", {}, ImGuiChildFlags_AlwaysUseWindowPadding );
        DrawClients();
        ImGui::EndChild();
    }

    auto AssistantPanel::DrawClients() -> void {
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
                case mcp::ClientTrust::eApproved: ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eSuccess ), "%s", MKT_LOC( "assistant_panel_client_approved" ).c_str() ); break;
                case mcp::ClientTrust::ePending: ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eWarning ), "%s", MKT_LOC( "assistant_panel_client_pending" ).c_str() ); break;
                case mcp::ClientTrust::eDenied: ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eError ), "%s", MKT_LOC( "assistant_panel_client_denied" ).c_str() ); break;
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
}// namespace mikoto::editor
