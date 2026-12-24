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

#include <ctime>

#include <glm/glm.hpp>

#include <Core/String.hh>

#include <Text/LocalizationService.hh>

#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Application/EditorState.hh>

#include <Panels/GamePreviewPanel.hh>

#include <Renderer/Gui/CanvasInput.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Game/GameRecorder.hh>
#include <Scripting/ScriptingService.hh>

#include <Ui/RmlUiService.hh>
#include <Ui/UiPanels.hh>

namespace mikoto::editor {

    using namespace core;
    using namespace scene;
    using namespace renderer;
    using namespace renderer::rhi;

    static constexpr cstr kRecordingFolder{ "Recordings" };
    static constexpr cstr kRecordingExtension{ ".mp4" };
    static constexpr u32 kRecordingFrameRate{ 60 };
    static constexpr ImVec4 kRecordColor{ 0.95f, 0.26f, 0.21f, 1.0f };

    // Of the button's height: the record dot's radius, and the stop square's half side and corners.
    static constexpr f32 kRecordDotRadius{ 0.25f };
    static constexpr f32 kRecordStopExtent{ 0.21f };
    static constexpr f32 kRecordStopRounding{ 0.06f };

    GamePreviewPanel::GamePreviewPanel( const GamePreviewPanelCreateInfo &description )
        : Panel{ "Game", "Game", description.mGroup, description.mIsToggleable },
          mState{ description.mState } {
        mPanelIsVisible = false;
    }

    auto GamePreviewPanel::FeedGameUi( const core::float2 pointer, const bool hovered ) -> bool {
        if ( !ui::RmlUiService::GetPtr() || !mState->mRuntimeActive ) {
            return false;
        }

        const auto taken{ ui::FeedViewInput( mState->mActiveScene, mState->mGameCamera, ui::UiInputFrame{
            .mPointer = pointer,
            .mInside = hovered,
            .mKeyboard = mPanelIsFocused,
            .mButtonsDown = {
                ImGui::IsMouseDown( ImGuiMouseButton_Left ),
                ImGui::IsMouseDown( ImGuiMouseButton_Right ),
                ImGui::IsMouseDown( ImGuiMouseButton_Middle ),
            },
            .mWheel = hovered ? ImGui::GetIO().MouseWheel : 0.0f,
        } ) };

        return taken.mPointer;
    }

    // A new file for every recording: Recordings/<scene> <date> <time>.mp4 in the project.
    static auto GetRecordingPath( const EditorState &state ) -> filesystem::Path {
        const auto scene{ state.mActiveScenePath.IsEmpty() ? eastl::string{ "Game" } : eastl::string{ state.mActiveScenePath.GetStem() } };
        const auto now{ std::time( nullptr ) };
        char moment[32]{};
        ( void )std::strftime( moment, std::size( moment ), "%Y-%m-%d %H-%M-%S", std::localtime( &now ) );
        const auto file{ string::Format( "{}/{} {}{}", kRecordingFolder, scene, moment, kRecordingExtension ) };
        return scripting::ProjectScripts::Resolve( eastl::string_view{ file } );
    }

    // A dot, or while recording a square and the time. Drawn as shapes: a font's icon is placed by its
    // text line, which leaves it off the button's center.
    static auto DrawRecordSymbol( const bool recording, const eastl::string &time ) -> void {
        const auto minimum{ ImGui::GetItemRectMin() };
        const float height{ ImGui::GetItemRectSize().y };
        const ImVec2 center{ minimum.x + height * 0.5f, minimum.y + height * 0.5f };
        const auto color{ ImGui::GetColorU32( kRecordColor ) };
        auto *draw{ ImGui::GetWindowDrawList() };

        if ( !recording ) {
            draw->AddCircleFilled( center, height * kRecordDotRadius, color );
            return;
        }

        const float extent{ height * kRecordStopExtent };
        draw->AddRectFilled( { center.x - extent, center.y - extent }, { center.x + extent, center.y + extent }, color, height * kRecordStopRounding );
        draw->AddText( { minimum.x + height, center.y - ImGui::GetFontSize() * 0.5f }, ImGui::GetColorU32( ImGuiCol_Text ), time.c_str() );
    }

    auto GamePreviewPanel::DrawRecordButton( const float2 corner ) -> bool {
        using scripting::GameRecorder;

        const bool recording{ GameRecorder::IsRecording() };
        const auto seconds{ static_cast<u32>( GameRecorder::GetTime() ) };
        const eastl::string time{ string::Format( "{:02}:{:02}", seconds / 60, seconds % 60 ) };
        const auto &style{ ImGui::GetStyle() };
        const float height{ ImGui::GetFrameHeight() };
        const float width{ recording ? height + ImGui::CalcTextSize( time.c_str() ).x + style.FramePadding.x : height };
        const bool supported{ GameRecorder::IsSupported() };

        ImGui::SetCursorScreenPos( { corner.x - width - style.ItemSpacing.x, corner.y + style.ItemSpacing.y } );
        ImGui::BeginDisabled( !supported );
        const bool pressed{ ImGui::Button( "##Record", { width, height } ) };
        DrawRecordSymbol( recording, time );
        ImGui::EndDisabled();
        const bool hovered{ ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) };

        if ( hovered ) {
            const auto text{ !supported ? MKT_LOC( "video_encoder_missing" ) : recording ? MKT_LOC( "game_preview_stop_recording" ) : MKT_LOC( "game_preview_record" ) };
            imgui::widget::TooltipText( text );
        }

        if ( pressed && recording ) {
            GameRecorder::Stop();
        }
        else if ( pressed ) {
            GameRecorder::Start( GetRecordingPath( *mState ), kRecordingFrameRate, mediaplayer::RecordQuality::eHigh );
        }

        return hovered;
    }

    auto GamePreviewPanel::OnRender( float ) -> void {
        mState->mGamePreviewRequested = false;
        mPanelIsFocused = false;
        mPanelIsHovered = false;

        const bool maximized{ mState->mScreenPresentTarget == ScreenPresentTarget::eGame };

        if ( !mPanelIsVisible && !maximized ) {
            if ( mState->mActiveScene ) {
                renderer::CancelCanvasInput( *mState->mActiveScene );
            }

            return;
        }

        ImGuiWindowFlags windowFlags{ ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse };

        if ( maximized ) {
            const auto &bounds{ mState->mMaximizedViewport };
            ImGui::SetNextWindowPos( { bounds.mX, bounds.mY } );
            ImGui::SetNextWindowSize( { glm::max( 1.0f, bounds.mWidth ), glm::max( 1.0f, bounds.mHeight ) } );
            ImGui::SetNextWindowViewport( ImGui::GetMainViewport()->ID );
            ImGui::SetNextWindowDockID( 0 );
            windowFlags |= ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                           ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
        }

        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{ 0.0f, 0.0f } );
        const bool visible{ imgui::BeginWindow( maximized ? "##MaximizedGame" : GetHeaderName().data(),
            maximized ? nullptr : &mPanelIsVisible, windowFlags ) };
        ImGui::PopStyleVar();

        if ( maximized && ImGui::IsWindowAppearing() ) {
            ImGui::SetWindowFocus();
        }

        mPanelIsFocused = visible && ( mPanelIsVisible || maximized ) && ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows );
        mPanelIsHovered = visible && ( mPanelIsVisible || maximized ) && ImGui::IsWindowHovered();

        if ( visible && ( mPanelIsVisible || maximized ) ) {
            if ( !mState->mGameRenderer ) {
                ImGui::TextWrapped( MKT_LOC( "game_preview_game_scene_rendering_is_unavailable_for_the_current_backend" ).c_str() );
            }
            else if ( !mState->mGameCamera ) {
                const auto message{ MKT_LOC( "game_preview_no_active_main_camera_add_a_camera_component_and_mark" ) };
                const auto available{ ImGui::GetContentRegionAvail() };
                imgui::CenteredText( message.c_str(), available.x, available.y, true );
            }
            else {
                const ImVec2 available{ ImGui::GetContentRegionAvail() };

                if ( available.x > 1.0f && available.y > 1.0f ) {
                    mState->mGamePreviewRequested = true;
                    mState->mGamePreviewSize = { available.x, available.y };
                    ImVec2 size{ available };

                    const ImVec2 cursor{ ImGui::GetCursorPos() };
                    ImGui::SetCursorPos( { cursor.x + ( available.x - size.x ) * 0.5f, cursor.y + ( available.y - size.y ) * 0.5f } );
                    auto texture{ mState->mGameRenderer->GetFinalImage() };

                    if ( texture ) {
                        imgui::widget::Image( texture, size );
                        const bool pictureHovered{ ImGui::IsItemHovered() };
                        const auto origin{ ImGui::GetItemRectMin() };
                        const bool recordHovered{ mState->mRuntimeActive && DrawRecordButton( { origin.x + size.x, origin.y } ) };
                        const bool hovered{ pictureHovered && !recordHovered };

                        if ( hovered && ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ||
                                            ImGui::IsMouseClicked( ImGuiMouseButton_Right ) || ImGui::IsMouseClicked( ImGuiMouseButton_Middle ) ) ) {
                            ImGui::SetWindowFocus();
                        }

                        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows );

                        const auto mouse{ ImGui::GetMousePos() };
                        const core::float2 pointer{ ( mouse.x - origin.x ) / size.x, ( mouse.y - origin.y ) / size.y };

                        // Game UI documents take the pointer and keys first ( see RuntimeLayer ).
                        const auto uiPointer{ FeedGameUi( pointer, hovered ) };
                        const auto *ui{ ui::RmlUiService::GetPtr() };
                        const auto uiKeyboard{ ui && mState->mRuntimeActive && mPanelIsFocused && ui->WantsKeyboard( ui::kScreenTarget ) };

                        scripting::ScriptingService::Get()->SetInputFocus(
                            mState->mRuntimeActive && mPanelIsFocused && !ImGui::GetIO().WantTextInput && !uiKeyboard, hovered && !uiPointer );
                        scripting::ScriptingService::Get()->SetGameView( pointer, { size.x, size.y } );

                        if ( mState->mRuntimeActive && mState->mActiveScene && ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows ) ) {
                            renderer::UpdateCanvasInput( *mState->mActiveScene, *mState->mGameCamera, pointer,
                                ImGui::IsMouseDown( ImGuiMouseButton_Left ), ImGui::IsMouseClicked( ImGuiMouseButton_Left ),
                                ImGui::IsMouseReleased( ImGuiMouseButton_Left ), hovered && !uiPointer );
                            // Keys and the gamepad navigate the canvases from the game itself
                            // ( scripting::GameUiInput ), gated by the input focus set above.
                        }
                        else if ( mState->mActiveScene ) {
                            renderer::CancelCanvasInput( *mState->mActiveScene );
                        }
                    }
                    else {
                        ImGui::TextUnformatted( MKT_LOC( "game_preview_preparing_game_preview" ).c_str() );
                    }
                }
            }
        }

        if ( ( !mState->mGamePreviewRequested || !mState->mRuntimeActive ) && mState->mActiveScene ) {
            renderer::CancelCanvasInput( *mState->mActiveScene );
        }

        ImGui::End();
    }

}// namespace mikoto::editor
