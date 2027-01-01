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

#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <imgui_internal.h>

#include <Core/String.hh>

#include <Text/LocalizationService.hh>

#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Application/EditorState.hh>
#include <Application/ViewReadouts.hh>

#include <Multiplayer/MultiplayerSystem.hh>

#include <Panels/GamePreviewPanel.hh>

#include <Renderer/Gui/CanvasInput.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Game/GameRecorder.hh>
#include <Scripting/Game/GameControls.hh>
#include <Scripting/Game/GameTouch.hh>
#include <Scripting/Behaviour/LuaDebugger.hh>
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

    // Between and around the views of several players, in pixels.
    static constexpr f32 kViewGap{ 2.0f };
    static constexpr f32 kPlayedBorder{ 2.0f };

    // Of the button's height: the record dot's radius, and the stop square's half side and corners.
    static constexpr f32 kRecordDotRadius{ 0.25f };
    static constexpr f32 kRecordStopExtent{ 0.21f };
    static constexpr f32 kRecordStopRounding{ 0.06f };

    GamePreviewPanel::GamePreviewPanel( const GamePreviewPanelCreateInfo &description )
        : Panel{ "Game", "Game", description.mGroup, description.mIsToggleable },
          mState{ description.mState },
          mWindow{ description.mWindow } {
        mPanelIsVisible = false;
    }

    auto GamePreviewPanel::FeedGameUi( const View &view, const core::float2 pointer, const bool hovered ) -> ui::UiViewInput {
        if ( !ui::RmlUiService::GetPtr() || !mState->mRuntimeActive ) {
            return {};
        }

        const auto taken{ ui::FeedViewInput( view.mWorld, view.mCamera, ui::UiInputFrame{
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

        // After its own text fields, ImGui turns off that the window sends typed characters.
        if ( taken.mKeyboard && mPanelIsFocused ) {
            ImGui::GetCurrentContext()->PlatformImeData.WantTextInput = true;
        }

        return taken;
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

    static auto DrawStandingStill( ImDrawList &draw, const ImVec2 &corner ) -> void {
        const auto text{ MKT_LOC( "debugger_standing_still" ) };
        const auto padding{ imgui::widget::GetFieldPadding() };
        const auto gap{ ImGui::GetStyle().ItemSpacing };
        const auto size{ ImGui::CalcTextSize( text.c_str() ) };
        const ImVec2 minimum{ corner.x + gap.x, corner.y + gap.y };
        draw.AddRectFilled( minimum, { minimum.x + size.x + 2.0f * padding.x, minimum.y + size.y + 2.0f * padding.y }, imgui::GetColorU32( imgui::ThemeColor::eOverlayBackground ), ImGui::GetStyle().FrameRounding );
        draw.AddText( { minimum.x + padding.x, minimum.y + padding.y }, ImGui::GetColorU32( ImGuiCol_Text ), text.c_str() );
    }

    auto GamePreviewPanel::CollectViews() const -> eastl::vector<View> {
        eastl::vector<View> views{ {
            .mWorld = mState->mActiveScene,
            .mCamera = mState->mGameCamera,
            .mRenderer = mState->mGameRenderer,
            .mSize = &mState->mGamePreviewSize,
            .mIsRequested = &mState->mGamePreviewRequested,
        } };

        for ( const auto &guest: mState->mPlayGuests ) {
            views.push_back( {
                .mWorld = guest->mWorld.GetPtr(),
                .mCamera = guest->mHasCamera ? &guest->mCamera : nullptr,
                .mRenderer = guest->mRenderer.get(),
                .mSize = &guest->mSize,
                .mIsRequested = &guest->mIsRequested,
            } );
        }

        return views;
    }

    auto GamePreviewPanel::DrawViews() -> void {
        const auto views{ CollectViews() };
        const auto origin{ ImGui::GetCursorScreenPos() };
        const auto available{ ImGui::GetContentRegionAvail() };

        // Two beside each other, three or four in two rows.
        const auto columns{ views.size() > 1 ? 2u : 1u };
        const auto rows{ ( static_cast<u32>( views.size() ) + columns - 1 ) / columns };
        const auto gap{ views.size() > 1 ? kViewGap : 0.0f };
        const float2 size{ ( available.x - gap * static_cast<f32>( columns - 1 ) ) / static_cast<f32>( columns ),
            ( available.y - gap * static_cast<f32>( rows - 1 ) ) / static_cast<f32>( rows ) };

        if ( size.x <= 1.0f || size.y <= 1.0f ) {
            return;
        }

        for ( u32 index{}; index < views.size(); ++index ) {
            const float2 cell{ static_cast<f32>( index % columns ), static_cast<f32>( index / columns ) };
            DrawView( views[index], index, float2{ origin.x, origin.y } + cell * ( size + gap ), size );
        }

        ImGui::SetCursorScreenPos( { origin.x, origin.y + available.y } );
        ImGui::Dummy( {} );
    }

    auto GamePreviewPanel::DrawView( const View &view, const u32 index, const float2 position, const float2 size ) -> void {
        const bool isAlone{ mState->mPlayGuests.empty() };
        const bool isFirst{ index == 0 };
        ImGui::PushID( static_cast<int>( index ) );
        ImGui::SetCursorScreenPos( { position.x, position.y } );

        if ( !view.mCamera || !view.mRenderer ) {
            const auto message{ MKT_LOC( "game_preview_no_active_main_camera_add_a_camera_component_and_mark" ) };

            if ( ImGui::BeginChild( "##NoCamera", { size.x, size.y } ) ) {
                imgui::CenteredText( message.c_str(), size.x, size.y, true );
            }

            ImGui::EndChild();
            ImGui::PopID();
            return;
        }

        *view.mIsRequested = true;
        *view.mSize = size;
        auto texture{ view.mRenderer->GetFinalImage() };

        if ( !texture ) {
            ImGui::TextUnformatted( MKT_LOC( "game_preview_preparing_game_preview" ).c_str() );
            ImGui::PopID();
            return;
        }

        imgui::widget::Image( texture, { size.x, size.y } );
        const bool pictureHovered{ ImGui::IsItemHovered() };
        const float2 end{ position + size };
        auto *draw{ ImGui::GetWindowDrawList() };
        const bool showsButtons{ !mState->mIsImmersive };
        const bool recordHovered{ isFirst && showsButtons && mState->mRuntimeActive && DrawRecordButton( { end.x, position.y } ) };

        // Outside Play it shows what the camera, or an open sequence, makes of the scene.
        if ( !mState->mRuntimeActive ) {
            const auto spacing{ ImGui::GetStyle().ItemSpacing };
            DrawPictureGuides( *draw, { position.x, position.y }, { end.x, end.y }, mState->mViewSettings.mGuides );

            if ( showsButtons ) {
                ImGui::SetCursorScreenPos( { end.x - ImGui::GetFrameHeight() - spacing.x, position.y + spacing.y } );
                DrawPictureGuidesButton( mState->mViewSettings.mGuides );
            }
        }

        // Its renderer has these settings only while a game runs ( EditorPlaySession ).
        ( void )DrawVehicleReadout( *view.mWorld, view.mRenderer->GetSettings().mView.mPhysicsDebug, *view.mCamera, { position.x, position.y }, { end.x, end.y }, end.y );

        const bool hovered{ pictureHovered && !recordHovered };

        if ( hovered && ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) || ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ||
                            ImGui::IsMouseClicked( ImGuiMouseButton_Middle ) ) ) {
            ImGui::SetWindowFocus();
            mState->mPlayedView = index;
            mCursorIsFreed = false;
        }

        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows );
        const bool isPlayed{ mState->mPlayedView == index };

        if ( !isAlone ) {
            const auto padding{ ImGui::GetStyle().FramePadding };
            const auto &name{ multiplayer::MultiplayerSystem::Find( *view.mWorld )->GetName() };
            draw->AddText( { position.x + padding.x * 2.0f, position.y + padding.y * 2.0f }, ImGui::GetColorU32( isPlayed ? ImGuiCol_Text : ImGuiCol_TextDisabled ), name.c_str() );

            if ( isPlayed ) {
                draw->AddRect( { position.x, position.y }, { end.x, end.y }, ImGui::GetColorU32( ImGuiCol_CheckMark ), 0.0f, ImDrawFlags_None, kPlayedBorder );
            }
        }

        // Nobody takes what is pressed while a script stands still.
        const bool isStopped{ scripting::LuaDebugger::Get().IsStopped() };

        if ( isStopped && isPlayed ) {
            DrawStandingStill( *draw, { position.x, position.y } );
        }

        if ( isPlayed && !isStopped ) {
            const auto mouse{ ImGui::GetMousePos() };
            const auto *viewport{ ImGui::GetWindowViewport() };
            const auto &cursor{ scripting::ScriptingService::Get()->GetCursor() };

            // A panel dragged out into a window of its own can hide the cursor but not keep it.
            if ( mState->mRuntimeActive && mPanelIsFocused && viewport == ImGui::GetMainViewport() ) {
                mCursorArea = {
                    .mPosition = int2{ position - float2{ viewport->Pos.x, viewport->Pos.y } },
                    .mSize = int2{ size },
                };
            }

            const ViewArea area{
                .mPosition = position - float2{ viewport->Pos.x, viewport->Pos.y },
                .mSize = size,
            };

            if ( cursor.IsLocked() ) {
                FeedView( view, area, float2{ 0.5f }, true );
            }
            else {
                FeedView( view, area, ( float2{ mouse.x, mouse.y } - position ) / size, hovered );
            }

            if ( mState->mRuntimeActive && mPanelIsFocused && !mCursorIsFreed && ( cursor.IsLocked() || ( hovered && !cursor.IsVisible() ) ) ) {
                ImGui::SetMouseCursor( ImGuiMouseCursor_None );
            }
        }
        else {
            renderer::CancelCanvasInput( *view.mWorld );
        }

        ImGui::PopID();
    }

    auto GamePreviewPanel::UpdateCursor() -> void {
        if ( !mState->mRuntimeActive ) {
            mCursorIsFreed = false;
        }
        else if ( mCursorArea && ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
            mCursorIsFreed = true;
        }

        scripting::ScriptingService::Get()->GetCursor().Update( *mWindow, mCursorArea.value_or( platform::WindowArea{} ), mCursorArea && !mCursorIsFreed );
    }

    auto GamePreviewPanel::CancelView( const View &view ) -> void {
        renderer::CancelCanvasInput( *view.mWorld );
        scripting::CancelGameTouch();
    }

    auto GamePreviewPanel::FeedView( const View &view, const ViewArea &area, const float2 pointer, const bool hovered ) -> void {
        // Game UI documents take the pointer and keys first ( see RuntimeLayer ).
        const auto [uiPointer, uiKeyboard]{ FeedGameUi( view, pointer, hovered ) };

        scripting::ScriptingService::Get()->SetInputFocus(
            mState->mRuntimeActive && mPanelIsFocused && !ImGui::GetIO().WantTextInput && !uiKeyboard, hovered && !uiPointer );
        scripting::ScriptingService::Get()->SetGameView( pointer, area.mSize );

        // Keys and the gamepad navigate the canvases from the game itself ( scripting::GameUiInput ),
        // gated by the input focus set above.
        if ( mState->mRuntimeActive && mPanelIsFocused ) {
            renderer::UpdateCanvasInput( *view.mWorld, *view.mCamera, pointer,
                ImGui::IsMouseDown( ImGuiMouseButton_Left ), ImGui::IsMouseClicked( ImGuiMouseButton_Left ) && !scripting::GameControls::IsRebinding(),
                ImGui::IsMouseReleased( ImGuiMouseButton_Left ), hovered && !uiPointer );
            scripting::UpdateGameTouch( *view.mWorld, *view.mCamera, {
                .mPosition = area.mPosition,
                .mSize = area.mSize,
                .mPointer = pointer,
                .mIsPointerDown = ImGui::IsMouseDown( ImGuiMouseButton_Left ),
                .mIsPointerNew = ImGui::IsMouseClicked( ImGuiMouseButton_Left ) && hovered && !uiPointer,
            } );
        }
        else {
            CancelView( view );
        }
    }

    auto GamePreviewPanel::OnRender( float ) -> void {
        mState->mGamePreviewRequested = false;
        mPanelIsFocused = false;
        mPanelIsHovered = false;
        mCursorArea.reset();

        const bool maximized{ mState->mScreenPresentTarget == ScreenPresentTarget::eGame };

        if ( !mPanelIsVisible && !maximized ) {
            if ( mState->mActiveScene ) {
                renderer::CancelCanvasInput( *mState->mActiveScene );
            }

            scripting::CancelGameTouch();
            UpdateCursor();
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

        if ( eastl::exchange( mTakesFocus, false ) ) {
            ImGui::SetNextWindowFocus();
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

        if ( mPanelIsFocused ) {
            mState->mLastView = ScreenPresentTarget::eGame;
        }

        if ( visible && ( mPanelIsVisible || maximized ) ) {
            if ( !mState->mGameRenderer ) {
                ImGui::TextWrapped( MKT_LOC( "game_preview_game_scene_rendering_is_unavailable_for_the_current_backend" ).c_str() );
            }
            else {
                DrawViews();
            }
        }

        if ( ( !mState->mGamePreviewRequested || !mState->mRuntimeActive ) && mState->mActiveScene ) {
            renderer::CancelCanvasInput( *mState->mActiveScene );
            scripting::CancelGameTouch();
        }

        UpdateCursor();
        ImGui::End();
    }

}// namespace mikoto::editor
