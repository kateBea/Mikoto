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

#include <array>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/String.hh>
#include <Text/LocalizationService.hh>

#include <Scene/World.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/IconsMaterialDesign.h>

#include <Panels/SceneControls.hh>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    static constexpr std::array<core::cstr, 3> kSceneControlIcons{ ICON_MD_PLAY_ARROW, ICON_MD_BOLT, ICON_MD_STOP };

    // Its width is the same with and without a number, so nothing beside it moves.
    MKT_NODISCARD static auto GetPlayersButtonWidth() -> float {
        return ImGui::CalcTextSize( ICON_MD_GROUP " 4" ).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    }

    MKT_NODISCARD static auto GetImmersiveButtonWidth() -> float {
        return ImGui::CalcTextSize( ICON_MD_ZOOM_OUT_MAP ).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    }

    static auto DrawImmersiveButton( EditorState &state ) -> void {
        if ( ImGui::Button( ICON_MD_ZOOM_OUT_MAP "###Immersive" ) ) {
            state.mCommands.mToggleImmersive();
        }

        imgui::SetCursorHandOnLastItemHovered();

        if ( ImGui::IsItemHovered() ) {
            const auto shortcut{ state.mCommands.mGetShortcut( "shortcut_toggle_immersive" ) };
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ 8.0f, 8.0f } };
            imgui::widget::TooltipText( string::Format( "{} ({})\n{}", MKT_LOC( "editor_immersive" ).c_str(), shortcut.c_str(), MKT_LOC( "editor_immersive_help" ).c_str() ) );
        }
    }

    // How many play, and how bad the line between them is.
    static auto DrawPlayOptions( EditorState &state ) -> void {
        constexpr core::f32 kMilliseconds{ 1000.0f };
        constexpr core::f32 kPercent{ 100.0f };
        constexpr core::f32 kMostDelay{ 500.0f };
        constexpr core::f32 kMostJitter{ 100.0f };
        constexpr core::f32 kMostLoss{ 30.0f };
        constexpr core::f32 kWidth{ 22.0f };

        auto &options{ state.mPlayOptions };
        auto &conditions{ options.mConditions };
        ImGui::SetNextWindowSize( { kWidth * ImGui::GetFontSize(), 0.0f } );
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ 10.0f, 10.0f } };

        if ( !ImGui::BeginPopup( "##PlayWith" ) ) {
            return;
        }

        if ( BeginPropertyTable( "##PlayOptions" ) ) {
            ImGui::BeginDisabled( state.mRuntimeActive );
            auto players{ static_cast<core::i32>( options.mPlayers ) };
            NextProperty( MKT_LOC( "play_with_players" ), MKT_LOC( "play_with_players_help" ) );

            if ( ImGui::SliderInt( "##Players", &players, 1, PlayOptions::kMostPlayers, "%d", ImGuiSliderFlags_AlwaysClamp ) ) {
                options.mPlayers = static_cast<core::u32>( players );
            }

            ImGui::EndDisabled();
            ImGui::BeginDisabled( options.mPlayers < 2 );
            auto delay{ conditions.mDelay * kMilliseconds };
            auto jitter{ conditions.mJitter * kMilliseconds };
            auto loss{ conditions.mLoss * kPercent };

            if ( DrawFloatRow( "play_with_delay", delay, { 0.0f, kMostDelay }, "%.0f ms", true, "play_with_delay_help" ) ) {
                conditions.mDelay = delay / kMilliseconds;
            }

            if ( DrawFloatRow( "play_with_jitter", jitter, { 0.0f, kMostJitter }, "%.0f ms", true, "play_with_jitter_help" ) ) {
                conditions.mJitter = jitter / kMilliseconds;
            }

            if ( DrawFloatRow( "play_with_loss", loss, { 0.0f, kMostLoss }, "%.0f %%", true, "play_with_loss_help" ) ) {
                conditions.mLoss = loss / kPercent;
            }

            ImGui::EndDisabled();
            ImGui::EndTable();
        }

        ImGui::EndPopup();
    }

    static auto DrawPlayersButton( EditorState &state ) -> void {
        const auto players{ state.mPlayOptions.mPlayers };
        const eastl::string text{ players > 1 ? string::Format( ICON_MD_GROUP " {}###PlayWith", players ) : eastl::string{ ICON_MD_GROUP "###PlayWith" } };

        if ( ImGui::Button( text.c_str(), { GetPlayersButtonWidth(), 0.0f } ) ) {
            ImGui::OpenPopup( "##PlayWith" );
        }

        imgui::SetCursorHandOnLastItemHovered();
        {
            imgui::ImGuiScopedStyleVar popupPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 8.0f, 8.0f } };
            imgui::widget::MakeHelpPopUpDelay( MKT_LOC( "play_with_title" ).c_str(), "", 1.5f );
        }

        DrawPlayOptions( state );
    }

    auto StartPlaying( EditorState &state ) -> void {
        if ( state.HasWorkspace() && state.mActiveScene && !state.mRuntimeActive && !state.mActiveScene->IsSimulating() ) {
            state.mCommands.mRequestPlay();
        }
    }

    auto StopPlaying( EditorState &state ) -> void {
        if ( state.mRuntimeActive ) {
            state.mCommands.mRequestStop();
        }
        else if ( state.HasWorkspace() && state.mActiveScene && state.mActiveScene->IsSimulating() ) {
            state.mActiveScene->SetState( scene::WorldState::eIdle );
        }
    }

    auto GetSceneControlsWidth( const SceneControlVisibility& visibility ) -> float {
        const std::array<bool, 3> visible{ visibility.mPlay, visibility.mSimulate, visibility.mStop };
        float width{};
        core::usize count{};

        for ( core::usize index{}; index < visible.size(); ++index ) {
            if ( visible[index] ) {
                width += ImGui::CalcTextSize( kSceneControlIcons[index] ).x + ImGui::GetStyle().FramePadding.x * 2.0f;
                ++count;
            }
        }

        if ( visibility.mPlay ) {
            width += GetPlayersButtonWidth() + GetImmersiveButtonWidth();
            count += 2;
        }

        return count > 0 ? width + ImGui::GetStyle().ItemSpacing.x * static_cast<float>( count - 1 ) : 0.0f;
    }

    auto DrawSceneControls( EditorState& state, const SceneControlVisibility& visibility ) -> void {
        const auto getHelp{ [&state]( const core::cstr key, const core::cstr shortcut ) {
            return string::Format( "{} ({})", MKT_LOC( key ).c_str(), state.mCommands.mGetShortcut( shortcut ).c_str() );
        } };
        const bool hasScene{ state.HasWorkspace() && state.mActiveScene };
        const bool running{ state.mRuntimeActive };
        const bool simulating{ hasScene && state.mActiveScene->IsSimulating() };
        const std::array<ImVec4, 3> colors{
            imgui::GetColor( imgui::ThemeColor::eSuccess ),
            imgui::GetColor( imgui::ThemeColor::eInfo ),
            imgui::GetColor( imgui::ThemeColor::eError )
        };
        const auto button{ [&]( core::usize index ) {
            ImGui::PushStyleColor( ImGuiCol_Text, colors[index] );
            const bool pressed{ ImGui::Button( kSceneControlIcons[index] ) };
            ImGui::PopStyleColor();
            return pressed;
        } };
        ImGui::BeginDisabled( !hasScene || running || simulating );

        if ( visibility.mPlay ) {
            if ( button( 0 ) ) {
                StartPlaying( state );
            }

            imgui::SetCursorHandOnLastItemHovered();
            imgui::ImGuiScopedStyleVar popupPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 8.0f, 8.0f } };
            imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 8.0f, 8.0f } };

            imgui::widget::MakeHelpPopUpDelay( getHelp( "viewport_play", "shortcut_play" ), "", 1.5f );
        }

        if ( visibility.mSimulate ) {
            if ( visibility.mPlay ) {
                ImGui::SameLine();
            }

            if ( button( 1 ) ) {
                state.mActiveScene->SetState( scene::WorldState::eSimulating );
            }

            imgui::SetCursorHandOnLastItemHovered();
            imgui::ImGuiScopedStyleVar popupPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 8.0f, 8.0f } };
            imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 8.0f, 8.0f } };

            imgui::widget::MakeHelpPopUpDelay( MKT_LOC( "viewport_simulate" ), "", 1.5f );
        }

        ImGui::EndDisabled();

        if ( visibility.mStop ) {
            if ( visibility.mPlay || visibility.mSimulate ) {
                ImGui::SameLine();
            }

            ImGui::BeginDisabled( !running && !simulating );

            if ( button( 2 ) ) {
                StopPlaying( state );
            }

            imgui::SetCursorHandOnLastItemHovered();
            {
                imgui::ImGuiScopedStyleVar popupPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 8.0f, 8.0f } };
                imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 8.0f, 8.0f } };

                imgui::widget::MakeHelpPopUpDelay( getHelp( "viewport_stop", "shortcut_stop" ), "", 1.5f );
            }

            ImGui::EndDisabled();
        }

        if ( visibility.mPlay ) {
            ImGui::SameLine();
            ImGui::BeginDisabled( !hasScene );
            DrawPlayersButton( state );
            ImGui::EndDisabled();
            ImGui::SameLine();
            DrawImmersiveButton( state );
        }
    }
}
