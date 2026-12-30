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
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <ranges>
#include <utility>

#include <imgui.h>
#include <imgui_internal.h>

#include <SDL3/SDL_filesystem.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/utility.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Theme/PopupStyle.hh>

#include <Animation/AnimationWorld.hh>

#include <Application/EditorRestart.hh>
#include <Application/GitWidgets.hh>
#include <Application/HomeScreen.hh>
#include <Application/ProjectCreationDialog.hh>
#include <Application/RendererTools.hh>
#include <Application/StarterWorld.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/MeshFactory.hh>
#include <Assets/TextureCook.hh>
#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Core/CVar.hh>
#include <Core/DateTime.hh>
#include <Engine/Engine.hh>
#include <Core/Exception.hh>
#include <Text/LocalizationService.hh>
#include <Core/Profiler.hh>

#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Logging/Logger.hh>

#include <Material/SkyboxMaterial.hh>
#include <Material/SurfaceMaterial.hh>
#include <Material/VolumeMaterial.hh>

#include <Math/Math.hh>

#include <Panels/AssetsBrowser.hh>
#include <Panels/AssistantPanel.hh>
#include <Panels/GamePreviewPanel.hh>
#include <Panels/GitPanel.hh>
#include <Panels/HierarchyPanel.hh>
#include <Panels/InspectorPanel.hh>
#include <Panels/PreferencesPanel.hh>
#include <Panels/RendererPanel.hh>
#include <Panels/EditorCameraPanel.hh>
#include <Panels/StatsPanel.hh>
#include <Panels/ViewportPanel.hh>

#include <Physics/PhysicSystem.hh>

#include <Platform/ActionManager.hh>
#include <Platform/CoreEvents.hh>
#include <Platform/InputSystem.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Gui/CanvasInput.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scene/Component.hh>
#include <Threading/TaskService.hh>

#include <Scene/World.hh>
#include <Scene/SceneManager.hh>

#include <Scripting/ScriptingService.hh>
#if defined( MIKOTO_EDITOR_TRACY_VIEWER )
#endif
#include <Application/RenderOutputViews.hh>
#include <Layers/EditorLayer.hh>
#include <Layers/EditorLayouts.hh>

#include <Panels/ContentBrowserPanel.hh>
#include <Panels/RuntimeConsolePanel.hh>

#include <Panels/SceneControls.hh>

#include <Layers/EditorWidgets.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::platform;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    static constexpr float kMcpDotRadius{ 4.0f };

    // A dot beside the Assistant button while agents can reach the editor: filled once one is approved.
    static auto DrawMcpIndicator( EditorMcp &mcp ) -> void {
        const float height{ ImGui::GetFrameHeight() };
        const ImVec2 position{ ImGui::GetCursorScreenPos() };
        core::usize connected{};

        for ( const auto &client: mcp.GetServer().GetClients() ) {
            connected += client.mTrust == mcp::ClientTrust::eApproved || client.mTrust == mcp::ClientTrust::eTrusted;
        }

        const ImVec2 center{ position.x + kMcpDotRadius * 2.0f, position.y + height * 0.5f };
        auto *draw{ ImGui::GetWindowDrawList() };

        if ( connected > 0 ) {
            draw->AddCircleFilled( center, kMcpDotRadius, imgui::GetColorU32( imgui::ThemeColor::eSuccess ) );
        }
        else {
            draw->AddCircle( center, kMcpDotRadius, ImGui::GetColorU32( ImGuiCol_TextDisabled ) );
        }

        ImGui::Dummy( { kMcpDotRadius * 4.0f, height } );

        if ( ImGui::IsItemHovered() ) {
            ImGui::SetTooltip( MKT_LOC( "editor_layer_mcp_status" ).c_str(), mcp.GetEndpoint().c_str(), static_cast<int>( connected ) );
        }

        ImGui::SameLine();
    }

    // The status bar shows imports that take longer: small models are done before anyone could read it.
    static constexpr f64 kShownImportSeconds{ 1.0 };

    // Only the clusters are counted; the other stages say what they do and for how long.
    static auto GetImportFraction( const asset::ModelImportStatus &import ) -> eastl::optional<f32> {
        if ( import.mStage != asset::ModelImportStage::eClusters || import.mDone == 0 || import.mTriangles == 0 ) {
            return eastl::nullopt;
        }

        return static_cast<f32>( static_cast<f64>( import.mDone ) / static_cast<f64>( import.mTriangles ) );
    }

    static auto GetImportStageText( const asset::ModelImportStage stage ) -> eastl::string {
        switch ( stage ) {
            case asset::ModelImportStage::eClusters:
                return MKT_LOC( "editor_status_clusters" );
            case asset::ModelImportStage::eSaving:
                return MKT_LOC( "editor_status_saving_model" );
            case asset::ModelImportStage::eUploading:
                return MKT_LOC( "editor_status_uploading_model" );
            default:
                return MKT_LOC( "editor_status_reading_model" );
        }
    }

    static auto FormatClock( const f64 seconds ) -> eastl::string {
        static constexpr u64 kMinute{ 60 };
        const auto whole{ static_cast<u64>( glm::max( 0.0, seconds ) ) };
        return string::Format( "{}:{:02}", whole / kMinute, whole % kMinute );
    }

    static auto FormatImportTime( const asset::ModelImportStatus &import ) -> eastl::string {
        // The first meshes say too little about the rest.
        static constexpr f32 kPredictableFraction{ 0.03f };
        const auto fraction{ GetImportFraction( import ) };

        if ( !fraction || *fraction < kPredictableFraction ) {
            return string::Format( fmt::runtime( MKT_LOC( "editor_status_elapsed" ).c_str() ), FormatClock( import.mSeconds ).c_str() );
        }

        const auto left{ import.mStageSeconds * ( 1.0 - *fraction ) / *fraction };
        return string::Format( fmt::runtime( MKT_LOC( "editor_status_elapsed_left" ).c_str() ), FormatClock( import.mSeconds ).c_str(), FormatClock( left ).c_str() );
    }

    auto EditorChrome::ShowsHome() const -> bool {
        return mShowsHome;
    }

    auto EditorChrome::IsGrowing() const -> bool {
        return mGrowingFrames > 0;
    }

    auto EditorChrome::ShrinkToHome() -> void {
        mShowsHome = true;
        mEditorWidth = mContext.mWindow->GetWidth();
        mEditorHeight = mContext.mWindow->GetHeight();
        mIsEditorMaximized = mContext.mWindow->IsMaximized();
        mContext.mWindow->SetSize( kHomeWindowWidth, kHomeWindowHeight );
    }

    auto EditorChrome::UpdateWindowSize() -> void {
        // The frame of the change still has the old size.
        static constexpr u32 kFramesToGrow{ 2 };

        if ( mGrowingFrames > 0 ) {
            --mGrowingFrames;
        }

        // Everything stays as it is until a project is read, so that the window changes only once.
        if ( mContext.mWorkspaceOperation.IsVisible() ) {
            return;
        }

        const bool showsHome{ !mContext.mEditorState->HasWorkspace() && !HasStartupProject() };

        if ( showsHome && !mShowsHome ) {
            ShrinkToHome();
        }
        else if ( !showsHome && mShowsHome ) {
            mShowsHome = false;
            mGrowingFrames = kFramesToGrow;
            mContext.mWindow->SetSize( mEditorWidth, mEditorHeight );

            if ( mIsEditorMaximized ) {
                mContext.mWindow->ToggleMaximized();
            }
        }
    }

    auto EditorChrome::InitTitleBar() -> void {
        // Before the window shows for the first time.
        if ( !HasStartupProject() ) {
            ShrinkToHome();
        }

        // The logo comes from the editor configuration ( [visual] in app-config.toml ).
        const auto logo{ CVarRegistry::Get()->GetValue<eastl::string>( "visual.logo" ) };

        if ( logo.empty() ) {
            MKT_CORE_LOGGER_WARN( "No editor logo configured ( [visual] logo in app-config.toml )." );
            return;
        }

        try {
            auto titleBarIconImage{ asset::ProcessImage2D( filesystem::Path{ logo } ) };

            if ( titleBarIconImage ) {
                if ( !mContext.mWindow->SetIcon(
                         as<const core::ubyte *>( titleBarIconImage->mBufferSpan->GetData() ),
                         as<core::i32>( titleBarIconImage->mWidth ),
                         as<core::i32>( titleBarIconImage->mHeight ) ) ) {
                    MKT_CORE_LOGGER_WARN( "Cannot set the editor window icon." );
                }

                if ( !mContext.mWindow->HasCustomTitleBar() ) {
                    return;
                }

                mContext.mTitleBarIcon = mContext.mDevice->CreateTexture( asset::DescribeTexture( *titleBarIconImage )
                    .SetName( "Editor title bar icon" )
                    .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource ) );
            }
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_WARN( "Cannot load the editor logo '{}': {}", logo.c_str(), error.what() );
        }
    }

    auto EditorChrome::PresentView( const ScreenPresentTarget target ) -> void {
        MKT_BEGIN_PROFILER();

        mContext.mLayer->SetCameraCapture( false );

        if ( auto *panel{ mContext.mPanelRegistry.Get<ViewportPanel>() } ) {
            panel->SuspendInput();
            panel->CancelPicking();
        }

        if ( mContext.mEditorState->mActiveScene ) {
            renderer::CancelCanvasInput( *mContext.mEditorState->mActiveScene );
        }

        scripting::ScriptingService::Get()->SetInputFocus( false, false );

        // Visibility and docking belong to the normal windows; maximized copies use separate ImGui IDs.
        mContext.mEditorState->mScreenPresentTarget = target;
    }

    auto EditorChrome::ToggleViewportPresentation( const ScreenPresentTarget target ) -> void {
        const auto &state{ *mContext.mEditorState };

        if ( state.mScreenPresentTarget != target ) {
            PresentView( target );
        }
        else if ( state.mIsImmersive ) {
            ToggleImmersive();
        }
        else {
            PresentView( ScreenPresentTarget::ePanels );
        }
    }

    auto EditorChrome::ToggleImmersive() -> void {
        MKT_BEGIN_PROFILER();
        auto &state{ *mContext.mEditorState };
        const bool isEntering{ !state.mIsImmersive };

        if ( isEntering ) {
            mTargetBefore = state.mScreenPresentTarget;
            mScreenModeBefore = mContext.mWindow->GetScreenMode();
            mImmersiveStart = ImGui::GetTime();

            if ( mTargetBefore == ScreenPresentTarget::ePanels ) {
                // The Game panel may have been closed since.
                const auto *game{ mContext.mPanelRegistry.Get<GamePreviewPanel>() };
                PresentView( state.mLastView == ScreenPresentTarget::eGame && game->IsVisible() ? ScreenPresentTarget::eGame : ScreenPresentTarget::eScene );
            }
        }
        else {
            PresentView( mTargetBefore );
        }

        state.mIsImmersive = isEntering;

        // Without it the view still fills the window.
        try {
            mContext.mWindow->SetScreenMode( isEntering ? platform::ScreenMode::eBorderless : mScreenModeBefore );
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "The screen mode did not change: {}", error.what() );
        }
    }

    auto EditorChrome::DrawImmersiveHint() const -> void {
        static constexpr f64 kShown{ 2.5 };// Seconds, and then it fades.
        static constexpr f64 kFade{ 0.5 };

        // In font sizes.
        static constexpr f32 kInset{ 0.8f };
        static constexpr f32 kTop{ 2.5f };
        static constexpr f32 kRounding{ 0.4f };

        const auto opacity{ static_cast<f32>( glm::clamp( ( kShown + kFade - ( ImGui::GetTime() - mImmersiveStart ) ) / kFade, 0.0, 1.0 ) ) };

        if ( opacity <= 0.0f ) {
            return;
        }

        const auto *viewport{ ImGui::GetMainViewport() };
        const auto unit{ ImGui::GetFontSize() };
        const auto text{ string::Format( fmt::runtime( MKT_LOC( "editor_immersive_leave" ).c_str() ), mContext.mMenuBar->GetShortcut( "shortcut_toggle_immersive" ).c_str() ) };
        const auto textSize{ ImGui::CalcTextSize( text.c_str() ) };
        const ImVec2 position{ viewport->GetCenter().x - textSize.x * 0.5f, viewport->Pos.y + kTop * unit };
        const auto inset{ kInset * unit };
        auto *draw{ ImGui::GetForegroundDrawList( ImGui::GetMainViewport() ) };
        draw->AddRectFilled( { position.x - inset, position.y - inset * 0.5f }, { position.x + textSize.x + inset, position.y + textSize.y + inset * 0.5f },
            ImGui::GetColorU32( ImGuiCol_PopupBg, opacity ), kRounding * unit );
        draw->AddText( position, ImGui::GetColorU32( ImGuiCol_Text, opacity ), text.c_str() );
    }

    auto EditorChrome::DrawHomeTitleBar() -> f32 {
        if ( !mContext.mWindow->HasCustomTitleBar() ) {
            return 0.0f;
        }

        const auto corner{ ImGui::GetWindowPos() };
        const auto height{ ImGui::GetFontSize() + kTitleBarVerticalPadding * 2.0f };
        ImGui::GetWindowDrawList()->AddRectFilled( corner, { corner.x + ImGui::GetWindowSize().x, corner.y + height }, ImGui::GetColorU32( ImGuiCol_TitleBg ) );
        ImGui::SetCursorScreenPos( corner );
        DrawTitleBarIcon();
        ImGui::SameLine( 0.0f, 0.0f );
        DrawTitleBarControls();
        return height;
    }

    auto EditorChrome::UpdateDockSpace() -> void {
        MKT_BEGIN_PROFILER_NAMED();
        UpdateWindowSize();

        const ImGuiWindowFlags windowFlags{
            ( mShowsHome ? ImGuiWindowFlags_None : ImGuiWindowFlags_MenuBar ) | ImGuiWindowFlags_NoDocking |
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus
        };

        // The panels stay docked behind the one view that shows.
        const bool isImmersive{ mContext.mEditorState->mIsImmersive && mContext.mEditorState->HasWorkspace() };
        const bool hidesBars{ isImmersive || mShowsHome };
        const auto *viewport{ ImGui::GetMainViewport() };
        const float statusHeight{ hidesBars ? 0.0f : ImGui::GetTextLineHeight() + 12.0f };
        ImGui::SetNextWindowPos( viewport->WorkPos );
        ImGui::SetNextWindowSize( { viewport->WorkSize.x, glm::max( 1.0f, viewport->WorkSize.y - statusHeight ) } );
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowRounding, 0.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 0.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, { 0.0f, 0.0f } );

        if ( mContext.mWindow->HasCustomTitleBar() ) {
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { ImGui::GetStyle().FramePadding.x, kTitleBarVerticalPadding } );
        }

        // Submit even when Begin returns false, keeping docked panels attached.
        imgui::BeginWindow( "EditorDockSpace", nullptr, windowFlags );

        if ( mContext.mWindow->HasCustomTitleBar() ) {
            ImGui::PopStyleVar();
        }

        ImGui::PopStyleVar( 3 );

        if ( !hidesBars ) {
            DrawUtilityBar();
        }

        const auto homeTitle{ mShowsHome ? DrawHomeTitleBar() : 0.0f };

        // Keep startup windows within the area between the utility bar and status bar.
        mContext.mWorkspacePosition = { viewport->WorkPos.x, hidesBars ? viewport->WorkPos.y + homeTitle : ImGui::GetCursorScreenPos().y };
        mContext.mWorkspaceSize = { viewport->WorkSize.x, viewport->WorkPos.y + viewport->WorkSize.y - statusHeight - mContext.mWorkspacePosition.y };

        // Panels share this minimum width, including those opened by a menu.
        ImGui::GetStyle().WindowMinSize.x = 300.0f;

        if ( ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_DockingEnable ) {
            // In the room that the panels will have.
            if ( !mShowsHome && !IsGrowing() ) {
                mContext.mLayouts->BuildStandard( ImGui::GetID( "MikotoDockEditor" ) );
            }

            const ImGuiDockNodeFlags flags{ !mShowsHome && !IsGrowing() && mContext.mEditorState->HasWorkspace() && mContext.mEditorState->mScreenPresentTarget == ScreenPresentTarget::ePanels
                                                ? ImGuiDockNodeFlags_None
                                                : ImGuiDockNodeFlags_KeepAliveOnly };

            // DockSpace lays out its tabs before the individual panels begin.
            const imgui::ImGuiScopedStyleVar tabPadding{ ImGuiStyleVar_FramePadding, imgui::kWindowTabPadding };
            ImGui::DockSpace( ImGui::GetID( "MikotoDockEditor" ), { 0.0f, 0.0f }, flags );
        }

        if ( !hidesBars ) {
            mContext.mMenuBar->DrawMainMenuBar();
        }

        ImGui::End();

        if ( isImmersive ) {
            DrawImmersiveHint();
        }

        if ( !hidesBars ) {
            DrawStatusBar();
        }

        DrawNoticeCorner( statusHeight );
    }

    auto EditorChrome::DrawNoticeCorner( const f32 statusHeight ) -> void {
        const auto *viewport{ ImGui::GetMainViewport() };
        const auto &state{ *mContext.mEditorState };
        mContext.mNotifications.DrawCorner( { viewport->WorkPos.x + viewport->WorkSize.x, viewport->WorkPos.y + viewport->WorkSize.y - statusHeight },
            state.mShowsNotices && !state.mIsImmersive );
    }

    auto EditorChrome::DrawStatusBar() -> void {
        MKT_BEGIN_PROFILER();

        const auto *viewport{ ImGui::GetMainViewport() };
        const float height{ ImGui::GetTextLineHeight() + 12.0f };

        ImGui::SetNextWindowPos( { viewport->WorkPos.x, viewport->WorkPos.y + viewport->WorkSize.y - height } );
        ImGui::SetNextWindowSize( { viewport->WorkSize.x, height } );
        ImGui::SetNextWindowViewport( viewport->ID );

        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ 10.0f, 5.0f } };
        const imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 4.0f, ImGui::GetStyle().ItemSpacing.y } };
        const imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_WindowRounding, 0.0f };
        const imgui::ImGuiScopedStyleVar border{ ImGuiStyleVar_WindowBorderSize, 0.0f };
        const imgui::ImGuiScopedStyleVar minimumSize{ ImGuiStyleVar_WindowMinSize, ImVec2{ 1.0f, 1.0f } };

        ImGui::PushStyleColor( ImGuiCol_WindowBg, ImGui::GetStyleColorVec4( ImGuiCol_MenuBarBg ) );

        constexpr ImGuiWindowFlags flags{
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
            ImGuiWindowFlags_NoFocusOnAppearing
        };

        if ( imgui::BeginWindow( "##EditorStatusBar", nullptr, flags ) ) {
            const auto position{ ImGui::GetWindowPos() };
            ImGui::GetWindowDrawList()->AddLine( position, { position.x + viewport->WorkSize.x, position.y }, ImGui::GetColorU32( ImGuiCol_Border ) );

            const float rowWidth{ glm::max( 0.0f, ImGui::GetContentRegionAvail().x ) };
            const float scale{ ImGui::GetFontSize() / 17.0f };
            const float selectionWidth{ glm::min( 220.0f * scale, rowWidth * 0.2f ) };
            const auto *activeScene{ mContext.mEditorState->HasWorkspace() ? mContext.mEditorState->mActiveScene : nullptr };

            const eastl::array<const char *, 3> states{
                MKT_LOC( "hierarchy_ready" ).c_str(), MKT_LOC( "stats_playing" ).c_str(), MKT_LOC( "stats_simulating" ).c_str()
            };

            constexpr eastl::array<const char *, 3> stateIcons{ ICON_MD_CHECK_CIRCLE, ICON_MD_PLAY_ARROW, ICON_MD_BOLT };
            const eastl::array<ImVec4, 3> stateColors{
                imgui::GetColor( imgui::ThemeColor::eSuccess ), imgui::GetColor( imgui::ThemeColor::eSuccess ), imgui::GetColor( imgui::ThemeColor::eInfo )
            };

            const WorldState state{ mContext.mEditorState->mRuntimeActive || ( activeScene && activeScene->IsPlaying() ) ?
                WorldState::ePlaying : activeScene && activeScene->IsSimulating() ? WorldState::eSimulating : WorldState::eIdle };

            float stateWidth{};
            const auto stateIndex{ core::as<core::usize>( state ) };

            for ( core::usize index{}; index < states.size(); ++index ) {
                stateWidth = glm::max( stateWidth, ImGui::CalcTextSize( states[index] ).x + ImGui::CalcTextSize( stateIcons[index] ).x + ImGui::CalcTextSize( " " ).x );
            }

            // Reserve the longest state label so playback changes cannot shift the next field.
            {
                const imgui::ImGuiScopedColor color{ ImGuiCol_Text, stateColors[stateIndex] };
                DrawStatusField( string::Format( "{} {}", stateIcons[stateIndex], states[stateIndex] ), stateWidth );
            }

            ImGui::SameLine();

            DrawStatusDivider();

            const eastl::string_view sceneName{ activeScene ? activeScene->GetName() : eastl::string_view{ MKT_LOC( "editor_status_no_scene" ) } };
            eastl::string sceneLabel{ MKT_LOC( "editor_status_scene" ) };
            sceneLabel += ": ";
            sceneLabel.append( sceneName.data(), sceneName.size() );

            DrawStatusField( sceneLabel, glm::min( ImGui::CalcTextSize( sceneLabel.c_str() ).x, 240.0f * scale ) );

            ImGui::SameLine();

            DrawStatusDivider();

            const auto counts{ engine::RuntimeConsole::Get()->GetLogCounts() };
            constexpr eastl::array levels{ engine::ConsoleLogLevel::eInfo, engine::ConsoleLogLevel::eWarning, engine::ConsoleLogLevel::eError };
            constexpr eastl::array icons{ ICON_MD_INFO, ICON_MD_WARNING, ICON_MD_ERROR };

            constexpr eastl::array keys{
                "runtime_console_info",
                "runtime_console_warn",
                "runtime_console_error"
            };

            const eastl::array colors{
                imgui::GetColor( imgui::ThemeColor::eInfo ),
                imgui::GetColor( imgui::ThemeColor::eWarning ),
                imgui::GetColor( imgui::ThemeColor::eError )
            };

            for ( core::usize index{}; index < levels.size(); ++index ) {
                if ( index != 0 ) {
                    ImGui::SameLine();
                }

                const auto count{ counts[core::as<core::usize>( levels[index] )] };
                const auto label{ string::Format( "{} {}", icons[index], count ) };
                ImGui::TextColored( colors[index], "%s", label.c_str() );
                imgui::widget::ItemTooltip( "%s: %zu", MKT_LOC( keys[index] ).c_str(), count );
            }

            if ( mContext.mEditorState->mShowStatusDateTime ) {
                // Refresh local conversion/formatting once per second, independent of frame rate.
                const auto now{ core::DateTime::UtcNow() };
                const auto second{ now.GetTicks() / core::DateTime::kTicksPerSecond };

                if ( second != mStatusClockSecond ) {
                    mStatusClockText = now.ToLocalTime().ToString( "yyyy-MM-dd HH:mm:ss" );
                    mStatusClockSecond = second;
                }

                ImGui::SameLine();

                DrawStatusDivider();

                // Reserve the widest possible digits, independent of the current time.
                float digitWidth{};
                for ( char digit{ '0' }; digit <= '9'; ++digit ) {
                    const eastl::array<char, 2> glyph{ digit, '\0' };
                    digitWidth = glm::max( digitWidth, ImGui::CalcTextSize( glyph.data() ).x );
                }

                const float clockWidth{ digitWidth * 14.0f + ImGui::CalcTextSize( "-- ::" ).x };
                {
                    const imgui::ImGuiScopedColor color{ ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) };
                    DrawStatusField( mStatusClockText, clockWidth );
                }

                imgui::widget::ItemTooltip( "%s", MKT_LOC( "editor_status_local_time" ).c_str() );
            }

            // Selection ends the left-hand information group without shifting the project/task group.
            eastl::string selection{ MKT_LOC( "editor_status_no_selection" ) };

            if ( activeScene && mContext.mEditorState->mSelectedEntityIDs.size() > 1 ) {
                selection = string::Format( "{} {}", mContext.mEditorState->mSelectedEntityIDs.size(), MKT_LOC( "editor_status_selected_entities" ) );
            }
            else if ( const auto *entity{ activeScene ? activeScene->FindByID( mContext.mEditorState->mSelectedEntityID ) : nullptr } ) {
                selection = entity->GetComponent<scene::TagComponent>().GetTag();
            }

            ImGui::SameLine();

            DrawStatusDivider();
            DrawStatusField( selection, selectionWidth );

            eastl::string status{};

            if ( mContext.mWorkspaceOperation.IsBusy() ) {
                status = string::Format( "{} {}", ICON_MD_HOURGLASS_EMPTY, mContext.mWorkspaceOperation.GetTitle() );
            }
            // Undo can change a document in a window the user isn't looking at: name the step.
            else if ( const auto notice{ mContext.mEditorState->mUndo.GetNotice() }; !notice.empty() ) {
                status = string::Format( "{} {}", ICON_MD_HISTORY, eastl::string{ notice }.c_str() );
            }
            else if ( mContext.mEditorState->mViewerMode ) {
                status = MKT_LOC( "editor_status_viewer" );
            }
            else if ( mContext.mProject ) {
                const bool dirty{ mContext.mEditorState->mHasUnsavedChanges };
                status = string::Format( "{} {}", dirty ? ICON_MD_SAVE : ICON_MD_CHECK_CIRCLE,
                    MKT_LOC( dirty ? "editor_status_unsaved_changes" : "editor_status_project_saved" ) );
            }
            else {
                status = MKT_LOC( "editor_status_no_project" );
            }

            const auto version{ string::Format( "{} {}", MKT_LOC( "editor_status_version" ),
                core::CVarRegistry::Get()->GetValue<eastl::string>( "engine.version", "?" ) ) };
            const auto *apiName{ renderer::rhi::GetGraphicsApiName( renderer::RenderSystem::Get()->GetActiveGraphicsApi() ) };
            const eastl::string api{ apiName ? apiName : MKT_LOC( "stats_unknown" ).c_str() };
            const float spacing{ ImGui::GetStyle().ItemSpacing.x * 2.0f };
            const float statusWidth{ ImGui::CalcTextSize( status.c_str() ).x };
            const float versionWidth{ ImGui::CalcTextSize( version.c_str() ).x };
            const float apiWidth{ ImGui::CalcTextSize( api.c_str() ).x };

            ImGui::SameLine();

            const auto rowStart{ ImGui::GetCursorPos() };
            const float gitWidth{ GetGitFooterWidth( mContext.mGit ) };
            const float gitSpace{ gitWidth > 0.0f ? gitWidth + spacing : 0.0f };
            const float bellSpace{ mContext.mNotifications.GetBellWidth() + spacing + gitSpace };
            const float remaining{ glm::max( 0.0f, ImGui::GetContentRegionAvail().x - bellSpace ) };
            const bool showApi{ remaining >= apiWidth };
            const float apiSpace{ showApi ? apiWidth + spacing : 0.0f };
            const bool showVersion{ remaining >= statusWidth + apiSpace + versionWidth + spacing * 2.0f };
            const float versionSpace{ showVersion ? versionWidth + spacing : 0.0f };
            const float trailingSpace{ versionSpace + apiSpace };
            const float activityWidth{ DrawBackgroundActivity( statusWidth + trailingSpace + bellSpace ) };
            const float statusSpace{ glm::max( 0.0f, remaining - activityWidth - trailingSpace ) };

            if ( statusSpace >= statusWidth ) {
                ImGui::SetCursorPos( { rowStart.x + remaining - statusWidth - trailingSpace, rowStart.y } );
                ImGui::TextUnformatted( status.c_str() );

                if ( mContext.mProject ) {
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "editor_status_project_settings_hint" ).c_str() );
                }
            }

            if ( showVersion && statusSpace >= statusWidth ) {
                ImGui::SetCursorPos( { rowStart.x + remaining - versionWidth - apiSpace, rowStart.y } );
                ImGui::TextDisabled( "%s", version.c_str() );
            }

            if ( showApi ) {
                ImGui::SetCursorPos( { rowStart.x + remaining - apiWidth, rowStart.y } );
                ImGui::TextDisabled( "%s", api.c_str() );
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "stats_graphics_api" ).c_str() );
            }

            ImGui::SetCursorPos( { rowStart.x + remaining + spacing, rowStart.y } );

            if ( DrawGitFooter( mContext.mGit, *mContext.mEditorState ) ) {
                mContext.mPanelRegistry.Get<GitPanel>()->ShowChanges();
            }

            ImGui::SetCursorPos( { rowStart.x + remaining + spacing + gitSpace, rowStart.y } );
            mContext.mNotifications.DrawBell();
        }

        ImGui::End();
        ImGui::PopStyleColor();
    }

    auto EditorChrome::DrawBackgroundActivity( core::f32 trailingWidth ) -> core::f32 {
        auto *assets{ asset::AssetRegistryService::GetPtr() };
        const auto now{ ImGui::GetTime() };

        // Query only queue IDs/counters, not the resident asset inventory or GPU memory statistics.
        if ( now >= mStatusWorkRefresh ) {
            mStatusLoadingProgress = assets ? assets->GetLoadingProgress() : asset::AssetLoadingProgress{};
            mStatusCompressionProgress = asset::GetTextureCompressionProgress();
            mStatusTasks = mContext.mBackgroundTasks.GetStatus();
            mStatusImports.clear();

            for ( auto &import: asset::MeshFactory::Get()->GetImports() ) {
                if ( import.mSeconds >= kShownImportSeconds ) {
                    mStatusImports.push_back( eastl::move( import ) );
                }
            }

            const auto *scene{ mContext.mEditorState->mActiveScene };
            mStatusExpansions = scene ? scene->GetModelExpansions() : eastl::vector<scene::ModelExpansion>{};

            const bool buildsShaders{ mContext.mEditorRenderer && GetDiagnostics( *mContext.mEditorRenderer ).GetPathShaderState() == renderer::PathShaderState::eBuilding };

            if ( !buildsShaders && mStatusShaderStart >= 0.0 && now - mStatusShaderStart >= kNoticedSeconds ) {
                mContext.mNotifications.Add( { .mKey = "shaders", .mLevel = NoticeLevel::eSuccess, .mTitle = MKT_LOC( "notifications_shaders_ready" ) } );
            }

            mStatusShaderStart = !buildsShaders ? -1.0 : mStatusShaderStart < 0.0 ? now : mStatusShaderStart;

            mStatusWorkRefresh = now + 0.15;
        }

        const auto &loading{ mStatusLoadingProgress };
        const usize pending{ loading.mQueued.size() + loading.mLoading.size() };
        const bool compressing{ !mStatusCompressionProgress.empty() };
        const bool workspace{ mContext.mWorkspaceOperation.IsBusy() };
        const bool tasks{ !mStatusTasks.empty() };
        const bool shaders{ mStatusShaderStart >= 0.0 };
        const bool busy{ pending != 0 || compressing || workspace || tasks || shaders || !mStatusImports.empty() || !mStatusExpansions.empty() };
        constexpr const char *popupID{ "##BackgroundTasks" };
        const float scale{ ImGui::GetFontSize() / 17.0f };

        // A clicked task list stays available if its final job finishes while it is open.
        // The indicator and divider still disappear as soon as the queue becomes idle.
        if ( !busy && !ImGui::IsPopupOpen( popupID ) ) {
            return 0.0f;
        }

        float occupiedWidth{};
        bool hovered{};

        if ( busy ) {
            eastl::string label{};
            eastl::string number{};
            eastl::optional<f32> progress{}; // none moves the bar without claiming a percentage

            // The longest work first.
            if ( !mStatusImports.empty() ) {
                const auto &import{ mStatusImports.front() };
                progress = GetImportFraction( import );
                label = GetImportStageText( import.mStage );
                number = progress ? string::Format( "{}%", as<u32>( *progress * 100.0f ) ) : FormatClock( import.mSeconds );
            }
            else if ( compressing ) {
                usize completed{}, total{};

                for ( const auto &texture: mStatusCompressionProgress ) {
                    completed += texture.mCompletedBlocks;
                    total += texture.mTotalBlocks;
                }

                progress = total ? as<f32>( completed ) / as<f32>( total ) : 0.0f;
                label = string::Format( "{} ({})", MKT_LOC( "editor_status_compressing" ), mStatusCompressionProgress.size() );
                number = string::Format( "{}%", as<u32>( *progress * 100.0f ) );
            }
            else if ( pending ) {
                // Finished requests, not progress inside one.
                progress = loading.mCompleted ? eastl::make_optional( as<f32>( loading.mCompleted ) / as<f32>( loading.mTotal ) ) : eastl::nullopt;
                label = MKT_LOC( "editor_status_loading" );
                number = string::Format( "{}/{}", loading.mCompleted, loading.mTotal );
            }
            else if ( !mStatusExpansions.empty() ) {
                const auto &expansion{ mStatusExpansions.front() };
                progress = as<f32>( expansion.mCreated ) / as<f32>( glm::max<usize>( expansion.mTotal, 1 ) );
                label = MKT_LOC( "editor_status_adding_objects" );
                number = string::Format( "{}/{}", expansion.mCreated, expansion.mTotal );
            }
            else if ( tasks ) {
                // The first task leads; the details list every running one.
                const auto &task{ mStatusTasks.front() };
                progress = task.mTotal ? eastl::make_optional( as<f32>( task.mCompleted ) / as<f32>( task.mTotal ) ) : eastl::nullopt;
                label = mStatusTasks.size() > 1 ? string::Format( "{} (+{})", task.mTitle, mStatusTasks.size() - 1 ) : task.mTitle;
                number = task.mTotal ? string::Format( "{}/{}", task.mCompleted, task.mTotal ) : eastl::string{ "1" };
            }
            else if ( workspace ) {
                label = MKT_LOC( "editor_status_working" );
                number = "1";
            }
            else if ( shaders ) {
                label = MKT_LOC( "editor_status_building_shaders" );
                number = FormatClock( now - mStatusShaderStart );
            }

            const float height{ ImGui::GetTextLineHeight() };
            const float gap{ 7.0f * scale };
            const float barWidth{ 64.0f * scale };
            const auto textSize{ ImGui::CalcTextSize( label.c_str() ) };
            const float width{ textSize.x + barWidth + ImGui::CalcTextSize( number.c_str() ).x + gap * 2.0f };
            const float dividerWidth{ 6.0f * scale + ImGui::GetStyle().ItemSpacing.x * 2.0f };
            occupiedWidth = width + dividerWidth;

            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + glm::max( 0.0f,
                                                               ImGui::GetContentRegionAvail().x - width - dividerWidth - trailingWidth ) );

            const auto position{ ImGui::GetCursorScreenPos() };
            const bool clicked{ ImGui::InvisibleButton( "##BackgroundActivity", { width, height } ) };
            hovered = ImGui::IsItemHovered( ImGuiHoveredFlags_DelayShort );
            auto *draw{ ImGui::GetWindowDrawList() };
            const auto textColor{ ImGui::GetColorU32( ImGuiCol_Text ) };
            draw->AddText( position, textColor, label.c_str() );

            const ImVec2 minimum{ position.x + textSize.x + gap, position.y + ( height - 6.0f * scale ) * 0.5f };
            const ImVec2 maximum{ minimum.x + barWidth, minimum.y + 6.0f * scale };
            draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_FrameBg ), 3.0f * scale );

            const float start{ progress ? 0.0f : glm::fract( as<f32>( now * 0.6 ) ) * 0.7f };
            const float end{ progress ? glm::clamp( *progress, 0.0f, 1.0f ) : start + 0.3f };

            if ( end > start ) {
                draw->AddRectFilled( { minimum.x + start * barWidth, minimum.y },
                    { minimum.x + end * barWidth, maximum.y }, ImGui::GetColorU32( ImGuiCol_PlotHistogram ), 3.0f * scale );
            }

            draw->AddText( { maximum.x + gap, position.y }, textColor, number.c_str() );

            ImGui::SameLine();
            DrawStatusDivider();

            if ( clicked ) {
                // Set the anchor once, above the footer. Mouse movement never repositions this popup.
                ImGui::OpenPopup( popupID );
                ImGui::SetNextWindowPos( { position.x + width, position.y - 8.0f * scale },
                    ImGuiCond_Appearing, { 1.0f, 1.0f } );
            }
        }

        // Native popups keep their position and provide wheel/scrollbar interaction.
        // https://github.com/ocornut/imgui/blob/v1.92.9b-docking/imgui_demo.cpp
        const bool popupOpen{ ImGui::IsPopupOpen( popupID ) };

        if ( !popupOpen && !hovered ) {
            return occupiedWidth;
        }

        const PopupStyle popupStyle{};
        const float maxHeight{ glm::min( 600.0f * scale, ImGui::GetMainViewport()->WorkSize.y * 0.75f ) };

        if ( popupOpen ) {
            ImGui::SetNextWindowSizeConstraints( { 460.0f * scale, 0.0f }, { 460.0f * scale, maxHeight } );

            if ( ImGui::BeginPopup( popupID, ImGuiWindowFlags_NoMove ) ) {
                DrawBackgroundActivityDetails( true );
                ImGui::EndPopup();
            }
        }
        else if ( hovered ) {
            ImGui::SetNextWindowSizeConstraints( { 360.0f * scale, 0.0f }, { 460.0f * scale, maxHeight } );

            if ( ImGui::BeginTooltip() ) {
                DrawBackgroundActivityDetails( false );
                ImGui::Separator();
                ImGui::TextDisabled( "%s", MKT_LOC( "editor_status_background_details_hint" ).c_str() );
                ImGui::EndTooltip();
            }
        }

        return occupiedWidth;
    }

    auto EditorChrome::DrawBackgroundActivityDetails( bool expanded ) -> void {
        auto *assets{ asset::AssetRegistryService::GetPtr() };
        const auto &loading{ mStatusLoadingProgress };
        const bool pending{ !loading.mLoading.empty() || !loading.mQueued.empty() };
        const bool compressing{ !mStatusCompressionProgress.empty() };
        const bool workspace{ mContext.mWorkspaceOperation.IsBusy() };
        const bool tasks{ !mStatusTasks.empty() };

        ImGui::PushTextWrapPos( 0.0f );
        ImGui::TextUnformatted( MKT_LOC( "editor_status_background_tasks" ).c_str() );

        const bool shaders{ mStatusShaderStart >= 0.0 };

        if ( !pending && !compressing && !workspace && !tasks && !shaders && mStatusImports.empty() && mStatusExpansions.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "editor_status_no_background_tasks" ).c_str() );
        }

        if ( workspace ) {
            ImGui::Separator();
            ImGui::TextUnformatted( mContext.mWorkspaceOperation.GetTitle().c_str() );
            ImGui::TextWrapped( "%s", mContext.mWorkspaceOperation.GetStage().c_str() );
        }

        if ( pending ) {
            ImGui::Separator();
            ImGui::Text( MKT_LOC( "editor_status_load_counts" ).c_str(), loading.mLoading.size(), loading.mQueued.size(),
                loading.mCompleted, loading.mTotal );

            const auto drawAssets{ [&]( const eastl::vector<asset::AssetID> &ids, const char *state ) {
                const usize limit{ expanded ? ids.size() : eastl::min<usize>( ids.size(), 3 ) };

                for ( usize index{}; index < eastl::min( ids.size(), limit ); ++index ) {
                    const auto metadata{ assets ? assets->FindMetadata( ids[index] ) : eastl::optional<asset::AssetMetadata>{} };
                    const eastl::string name{ metadata ? eastl::string{ metadata->GetPath().GetFilename() } : string::Format( "#{}", ids[index] ) };
                    ImGui::TextWrapped( "%s: %s", state, name.c_str() );
                }

                if ( ids.size() > limit ) {
                    ImGui::TextDisabled( MKT_LOC( "editor_status_more_tasks" ).c_str(), ids.size() - limit );
                }
            } };

            drawAssets( loading.mLoading, MKT_LOC( "editor_status_loading" ).c_str() );
            drawAssets( loading.mQueued, MKT_LOC( "editor_status_queued" ).c_str() );
        }

        for ( const auto &import: mStatusImports ) {
            static constexpr f64 kMillion{ 1'000'000.0 };
            static constexpr f64 kGigabyte{ 1024.0 * 1024.0 * 1024.0 };
            ImGui::SeparatorText( GetImportStageText( import.mStage ).c_str() );
            ImGui::TextWrapped( "%s", eastl::string{ import.mModel.GetFilename() }.c_str() );
            ImGui::TextDisabled( "%s", FormatImportTime( import ).c_str() );

            const auto fraction{ GetImportFraction( import ) };

            if ( !fraction && import.mStage != asset::ModelImportStage::eClusters ) {
                ImGui::ProgressBar( -as<f32>( ImGui::GetTime() ), { -1.0f, 0.0f }, "" );
                continue;
            }

            ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "editor_status_clusters_details" ).c_str() ), as<f64>( import.mDone ) / kMillion, as<f64>( import.mTriangles ) / kMillion,
                as<f64>( import.mMemory ) / kGigabyte, as<f64>( import.mDisk ) / kGigabyte ).c_str() );

            const auto percent{ string::Format( "{:.1f}%", fraction.value_or( 0.0f ) * 100.0f ) };

            if ( !expanded ) {
                ImGui::ProgressBar( fraction.value_or( 0.0f ), { -1.0f, 0.0f }, percent.c_str() );
                continue;
            }

            const auto cancelLabel{ MKT_LOC( import.mIsCancelled ? "editor_status_cancelling_task" : "editor_status_cancel_task" ) };
            const float buttonWidth{ ImGui::CalcTextSize( cancelLabel.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
            ImGui::ProgressBar( fraction.value_or( 0.0f ), { -( buttonWidth + ImGui::GetStyle().ItemSpacing.x ), 0.0f }, percent.c_str() );
            ImGui::SameLine();
            ImGui::BeginDisabled( import.mIsCancelled );
            ImGui::PushID( import.mModel.GetC_Str() );

            if ( ImGui::Button( cancelLabel.c_str() ) ) {
                asset::MeshFactory::Get()->CancelImport( import.mModel );
                mStatusWorkRefresh = 0.0;
            }

            ImGui::PopID();
            ImGui::EndDisabled();
        }

        for ( const auto &expansion: mStatusExpansions ) {
            const auto count{ string::Format( "{}/{}", expansion.mCreated, expansion.mTotal ) };
            ImGui::SeparatorText( MKT_LOC( "editor_status_adding_objects" ).c_str() );
            ImGui::TextWrapped( "%s", expansion.mName.c_str() );
            ImGui::ProgressBar( as<f32>( expansion.mCreated ) / as<f32>( glm::max<usize>( expansion.mTotal, 1 ) ), { -1.0f, 0.0f }, count.c_str() );
        }

        if ( shaders ) {
            ImGui::SeparatorText( MKT_LOC( "editor_status_building_shaders" ).c_str() );
            ImGui::TextWrapped( "%s", MKT_LOC( "editor_status_building_shaders_details" ).c_str() );
            ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "editor_status_elapsed" ).c_str() ), FormatClock( ImGui::GetTime() - mStatusShaderStart ).c_str() ).c_str() );
            ImGui::ProgressBar( -as<f32>( ImGui::GetTime() ), { -1.0f, 0.0f }, "" );
        }

        for ( const auto &task: mStatusTasks ) {
            ImGui::SeparatorText( task.mTitle.c_str() );

            if ( !task.mItem.empty() ) {
                ImGui::TextWrapped( "%s", task.mItem.c_str() );
            }

            const float fraction{ task.mTotal ? as<f32>( task.mCompleted ) / as<f32>( task.mTotal ) : 0.0f };
            const auto count{ string::Format( "{}/{}", task.mCompleted, task.mTotal ) };

            // The popup can cancel; the hover tooltip only shows. The worker stops after its current item.
            if ( !expanded ) {
                ImGui::ProgressBar( fraction, { -1.0f, 0.0f }, count.c_str() );
                continue;
            }

            const auto cancelLabel{ MKT_LOC( task.mCancelling ? "editor_status_cancelling_task" : "editor_status_cancel_task" ) };
            const float buttonWidth{ ImGui::CalcTextSize( cancelLabel.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
            ImGui::ProgressBar( fraction, { -( buttonWidth + ImGui::GetStyle().ItemSpacing.x ), 0.0f }, count.c_str() );
            ImGui::SameLine();
            ImGui::BeginDisabled( task.mCancelling );
            ImGui::PushID( task.mKey.c_str() );

            if ( ImGui::Button( cancelLabel.c_str() ) ) {
                mContext.mBackgroundTasks.Cancel( task.mKey );
                mStatusWorkRefresh = 0.0;
            }

            ImGui::PopID();
            ImGui::EndDisabled();
        }

        if ( compressing ) {
            ImGui::SeparatorText( MKT_LOC( "editor_status_compressing" ).c_str() );

            const usize count{ expanded ? mStatusCompressionProgress.size() : eastl::min<usize>( mStatusCompressionProgress.size(), 3 ) };

            for ( usize index{}; index < count; ++index ) {
                const auto &texture{ mStatusCompressionProgress[index] };
                const eastl::string name{ texture.mPath.IsEmpty() ? eastl::string{ MKT_LOC( "editor_status_generated_texture" ) }
                                                                  : eastl::string{ texture.mPath.GetFilename() } };
                const float fraction{ as<f32>( texture.mCompletedBlocks ) / as<f32>( texture.mTotalBlocks ) };
                const auto percent{ string::Format( "{}%", as<u32>( fraction * 100.0f ) ) };
                ImGui::TextWrapped( "%s", name.c_str() );
                ImGui::TextDisabled( "%s | %u x %u", asset::GetImageFormatName( texture.mFormat ),
                    texture.mWidth, texture.mHeight );
                ImGui::ProgressBar( fraction, { -1.0f, 0.0f }, percent.c_str() );
            }

            if ( mStatusCompressionProgress.size() > count ) {
                ImGui::TextDisabled( MKT_LOC( "editor_status_more_tasks" ).c_str(), mStatusCompressionProgress.size() - count );
            }
        }

        ImGui::PopTextWrapPos();
    }

    auto EditorChrome::DrawTitleBarIcon() -> void {
        if ( !mContext.mWindow->HasCustomTitleBar() ) {
            return;
        }

        // Draw Gradient
        const float height{ ImGui::GetFontSize() + kTitleBarVerticalPadding * 2.0f };
        const float size{ height - 6.0f };
        constexpr float sidePadding{ 12.0f };
        const ImVec2 origin{ ImGui::GetWindowPos() };
        const ImVec2 min{ origin.x + sidePadding, origin.y + ( height - size ) * 0.5f };
        auto *draw{ ImGui::GetWindowDrawList() };
        DrawHeaderGlow( origin, ImGui::GetWindowSize().x, height, mContext.mEditorState->mHeaderGradientColor );

        if ( mContext.mTitleBarIcon ) {
            draw->AddImage( imgui::ImGuiService::Get()->GetTextureID( mContext.mTitleBarIcon ), min, { min.x + size, min.y + size } );
        }
        else {
            const ImVec2 textSize{ ImGui::CalcTextSize( "M" ) };
            draw->AddText( { min.x + ( size - textSize.x ) * 0.5f, origin.y + ( height - textSize.y ) * 0.5f },
                ImGui::GetColorU32( ImGuiCol_Text ), "M" );
        }
        // Reserve horizontal space without changing the menu's text baseline.
        ImGui::Dummy( { size + sidePadding * 2.0f, 0.0f } );
    }

    auto EditorChrome::DrawTitleBarControls() -> void {
        if ( !mContext.mWindow->HasCustomTitleBar() ) {
            return;
        }

        const auto *viewport{ ImGui::GetMainViewport() };
        const ImVec2 origin{ ImGui::GetWindowPos() };
        const float height{ ImGui::GetFontSize() + kTitleBarVerticalPadding * 2.0f };
        const float buttonHeight{ ImGui::GetFontSize() + 12.0f };
        const float buttonWidth{ buttonHeight * 1.25f };
        const float controlsX{ origin.x + ImGui::GetWindowSize().x - buttonWidth * 3.0f };
        const float dragStart{ ImGui::GetCursorScreenPos().x + 12.0f };
        const float dragWidth{ glm::max( 0.0f, controlsX - dragStart ) };
        const bool blocked{ ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel ) };

        mContext.mWindow->SetTitleBarDragArea(
            ( dragStart - viewport->Pos.x ) / viewport->Size.x,
            ( origin.y - viewport->Pos.y ) / viewport->Size.y,
            blocked ? 0.0f : dragWidth / viewport->Size.x, height / viewport->Size.y );

        auto *draw{ ImGui::GetWindowDrawList() };
#if defined( MIKOTO_DISTRIBUTION )
        constexpr auto name{ "Mikoto" };
#elif defined( NDEBUG )
        constexpr auto name{ "Mikoto [RELEASE]" };
#else
        constexpr auto name{ "Mikoto [DEBUG]" };
#endif
        // Sample the caption twice a second so the FPS readout stays readable.
        if ( mShowsHome ) {
            mTitleBarText = "Mikoto";
            mNextTitleBarRefresh = 0.0;
        }
        else if ( mTitleBarText.empty() || ImGui::GetTime() >= mNextTitleBarRefresh ) {
            mTitleBarText = string::Format( "{} | FPS: {:.0f}", name, ImGui::GetIO().Framerate );
            mNextTitleBarRefresh = ImGui::GetTime() + 0.5;
        }

        const ImVec2 titleSize{ ImGui::CalcTextSize( mTitleBarText.c_str() ) };
        const float titleX{ origin.x + ( ImGui::GetWindowSize().x - titleSize.x ) * 0.5f };
        const bool titleFits{ titleX >= dragStart && titleX + titleSize.x + 12.0f <= controlsX };

        if ( titleFits ) {
            draw->AddText( { titleX, origin.y + ( height - titleSize.y ) * 0.5f },
                ImGui::GetColorU32( ImGuiCol_Text ), mTitleBarText.c_str() );
        }

        const eastl::string projectName{ mContext.mEditorState->mViewerMode && mContext.mProject ? string::Format( "{} · {}", MKT_LOC( "scene_viewer_label" ).c_str(), eastl::string{ mContext.mProject->GetName() }.c_str() )
                                         : mContext.mProject                                      ? eastl::string{ mContext.mProject->GetName() }
                                                                                                  : eastl::string{} };

        if ( !projectName.empty() ) {
            const ImVec2 textSize{ ImGui::CalcTextSize( projectName.c_str() ) };
            const float badgeRight{ controlsX - 88.0f };
            const float badgeLeftLimit{ titleFits ? titleX + titleSize.x + 24.0f : dragStart };
            const float badgeWidth{ glm::min( glm::min( textSize.x + 56.0f, 248.0f ), badgeRight - badgeLeftLimit ) };

            if ( badgeWidth >= 64.0f ) {
                // Attach the project outline to the top edge of the title bar.
                const ImVec2 min{ badgeRight - badgeWidth, origin.y };
                const ImVec2 max{ badgeRight, origin.y + height - 4.0f };
                const ImVec4 background{ ImGui::GetStyleColorVec4( ImGuiCol_MenuBarBg ) };
                const ImU32 outline{ ImGui::GetColorU32( ImVec4{ background.x * 0.8f, background.y * 0.8f, background.z * 0.8f, background.w } ) };
                draw->AddRect( min, max, outline, 4.0f, ImDrawFlags_RoundCornersBottom, 1.0f );
                draw->PushClipRect( { min.x + 10.0f, min.y }, { max.x - 10.0f, max.y }, true );
                draw->AddText( { min.x + glm::max( 10.0f, ( badgeWidth - textSize.x ) * 0.5f ), origin.y + ( height - textSize.y ) * 0.5f },
                    ImGui::GetColorU32( ImGuiCol_Text ), projectName.c_str() );
                draw->PopClipRect();
            }
        }

        const std::array labels{ MKT_LOC( "editor_layer_minimize" ).c_str(), MKT_LOC( "editor_layer_maximize_restore" ).c_str(), MKT_LOC( "editor_layer_close_editor" ).c_str() };

        for ( int index{}; index < 3; ++index ) {
            const ImVec2 min{ controlsX + buttonWidth * index, origin.y };
            const ImVec2 max{ min.x + buttonWidth, min.y + buttonHeight };
            ImGui::SetCursorScreenPos( min );
            const bool clicked{ ImGui::InvisibleButton( labels[index], { buttonWidth, buttonHeight } ) };
            const bool hovered{ ImGui::IsItemHovered() };

            if ( hovered ) {
                draw->AddRectFilled( min, max, index == 2 ? imgui::GetColorU32( imgui::ThemeColor::eError ) : ImGui::GetColorU32( ImGuiCol_ButtonHovered ) );
                mikoto::imgui::widget::ItemTooltip( "%s", labels[index] );
                ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
            }

            const ImU32 color{ hovered && index == 2 ? imgui::GetColorU32( imgui::ThemeColor::eOverlayText ) : ImGui::GetColorU32( ImGuiCol_Text ) };
            const ImVec2 center{ ( min.x + max.x ) * 0.5f, ( min.y + max.y ) * 0.5f };
            const float radius{ ImGui::GetFontSize() * 0.28f };

            if ( index == 0 ) {
                draw->AddLine( { center.x - radius, center.y }, { center.x + radius, center.y }, color, 1.4f );
            }
            else if ( index == 1 ) {
                if ( mContext.mWindow->IsMaximized() ) {
                    draw->AddRect( { center.x - radius + 3, center.y - radius - 3 }, { center.x + radius + 3, center.y + radius - 3 }, color );
                }

                draw->AddRect( { center.x - radius, center.y - radius }, { center.x + radius, center.y + radius }, color );
            }
            else {
                draw->AddLine( { center.x - radius, center.y - radius }, { center.x + radius, center.y + radius }, color, 1.4f );
                draw->AddLine( { center.x - radius, center.y + radius }, { center.x + radius, center.y - radius }, color, 1.4f );
            }

            if ( clicked ) {
                if ( index == 0 ) {
                    mContext.mWindow->Minimize();
                }
                else if ( index == 1 ) {
                    mContext.mWindow->ToggleMaximized();
                }
                else {
                    mContext.mWindow->RequestClose();
                }
            }
        }
    }

    // At the right end of the bar: the playback buttons, and the workspaces after a gap, so that nobody switches while stopping a game.
    auto EditorChrome::DrawPlayAndWorkspaces() -> void {
        // In font sizes.
        static constexpr float kGap{ 2.0f };
        static constexpr float kSmallestGap{ 0.75f };

        const auto &toolbar{ mContext.mEditorState->mToolbarSettings };
        const SceneControlVisibility controls{ toolbar.mPlay, toolbar.mSimulate, toolbar.mStop };
        const auto unit{ ImGui::GetFontSize() };
        const auto start{ ImGui::GetCursorPosX() + kSmallestGap * unit };
        const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };
        float controlsWidth{};

        {
            const imgui::ImGuiScopedStyleVar controlSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 8.0f, 4.0f } };
            controlsWidth = GetSceneControlsWidth( controls );
        }

        const auto gap{ controlsWidth > 0.0f ? kGap * unit : 0.0f };
        const auto room{ end - start - controlsWidth - gap };
        const auto workspacesStart{ end - mContext.mLayouts->GetBarWidth( room ) };

        if ( controlsWidth > 0.0f ) {
            const imgui::ImGuiScopedStyleVar controlSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 8.0f, 4.0f } };
            ImGui::SetCursorPosX( glm::max( start, workspacesStart - gap - controlsWidth ) );
            DrawSceneControls( *mContext.mEditorState, controls );
            ImGui::SameLine();
        }

        ImGui::SetCursorPosX( glm::max( start + controlsWidth + gap, workspacesStart ) );
        mContext.mLayouts->DrawBar( room );
    }

    auto EditorChrome::DrawUtilityBar() -> void {
        // The buttons ( all a frame tall ) sit in the middle of the bar below its top line: the
        // padding above them is the line plus half of what the bar has to spare, and the panels start right at the bar's bottom edge,
        // with no item spacing below it, so the bar you see is exactly the one they are centred in.
        static constexpr ImVec2 kUtilityFramePadding{ 10.0f, 5.0f };
        static constexpr float kUtilityHorizontalPadding{ 12.0f };
        static constexpr float kUtilityTopBorder{ 1.0f };// The line along the bar's top edge.

        const float height{ UtilityBarHeight() };
        const float frameHeight{ ImGui::GetFontSize() + kUtilityFramePadding.y * 2.0f };
        const float verticalPadding{ glm::max( 0.0f, ( height + kUtilityTopBorder - frameHeight ) * 0.5f ) };
        const float barBottom{ ImGui::GetCursorScreenPos().y + height };

        const bool compact{ ImGui::GetContentRegionAvail().x < 900.0f };
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, { kUtilityHorizontalPadding, verticalPadding } );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, kUtilityFramePadding );
        ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 3.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { 3.0f, 4.0f } );
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_WindowBg ) );

        if ( ImGui::BeginChild( "EditorUtilities", { 0.0f, height }, ImGuiChildFlags_AlwaysUseWindowPadding,
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_HorizontalScrollbar ) ) {
            auto *draw{ ImGui::GetWindowDrawList() };
            const ImVec2 position{ ImGui::GetWindowPos() };
            const ImVec2 size{ ImGui::GetWindowSize() };

            draw->AddLine( position, { position.x + size.x, position.y }, ImGui::GetColorU32( ImGuiCol_Border ) );

            draw->AddLine( { position.x, position.y + size.y - 1.0f },
                { position.x + size.x, position.y + size.y - 1.0f }, ImGui::GetColorU32( ImGuiCol_Border ) );

            const auto button{ [compact]( const char *icon, const char *id, const char *labelKey, const char *tooltip ) {
                const char *label{ MKT_LOC( labelKey ).c_str() };
                const auto text{ string::Format( "{}{}{}##{}", icon, compact ? "" : "  ", compact ? "" : label, id ) };
                const bool clicked{ imgui::widget::ToolbarButton( id, text.c_str(), tooltip ) };
                ImGui::SameLine();
                return clicked;
            } };
            const auto divider{ []() {
                const ImVec2 pos{ ImGui::GetCursorScreenPos() };
                const float size{ ImGui::GetFrameHeight() };
                ImGui::GetWindowDrawList()->AddLine( { pos.x + 6.0f, pos.y + 3.0f },
                    { pos.x + 6.0f, pos.y + size - 3.0f }, ImGui::GetColorU32( ImGuiCol_Separator ) );
                ImGui::Dummy( { 12.0f, size } );
                ImGui::SameLine();
            } };

            const bool hasScene{ mContext.mEditorState->HasWorkspace() && mContext.mEditorState->mActiveScene };
            const bool running{ mContext.mEditorState->mRuntimeActive };
            const bool simulating{ hasScene && mContext.mEditorState->mActiveScene->IsSimulating() };
            const auto &toolbar{ mContext.mEditorState->mToolbarSettings };
            ImGui::BeginDisabled( !hasScene || running || simulating );

            if ( toolbar.mSave && button( ICON_MD_SAVE, "Save", "editor_layer_save", MKT_LOC( "editor_layer_save_scene_ctrl_s" ).c_str() ) ) {
                mContext.mWorkspace->SaveScene();
            }

            if ( toolbar.mOpen && button( ICON_MD_FOLDER_OPEN, "Open", "editor_layer_open", MKT_LOC( "editor_layer_open_scene_ctrl_l" ).c_str() ) ) {
                mContext.mWorkspace->OpenScene();
            }

            ImGui::EndDisabled();

            if ( ( toolbar.mSave || toolbar.mOpen ) && ( toolbar.mGame || toolbar.mRenderer || toolbar.mStats || toolbar.mPreferences || toolbar.mAssistant ) ) {
                divider();
            }

            if ( toolbar.mGame && button( ICON_MD_VIDEOGAME_ASSET, "Game", "editor_layer_game", MKT_LOC( "editor_layer_show_the_main_camera_game_preview" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<GamePreviewPanel>()->SetVisible( true );
            }

            if ( toolbar.mRenderer && button( ICON_MD_TUNE, "Renderer", "editor_layer_renderer", MKT_LOC( "editor_layer_open_renderer_settings" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<RendererPanel>()->SetVisible( true );
            }

            if ( toolbar.mStats && button( ICON_MD_BAR_CHART, "Stats", "editor_layer_stats", MKT_LOC( "editor_layer_show_performance_statistics" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<StatsPanel>()->SetVisible( true );
            }

            if ( toolbar.mPreferences && button( ICON_MD_SETTINGS, "Preferences", "editor_layer_preferences", MKT_LOC( "editor_layer_open_editor_preferences" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<PreferencesPanel>()->SetVisible( true );
            }

            if ( toolbar.mAssistant && button( ICON_MD_AUTO_AWESOME, "Assistant", "editor_layer_assistant", MKT_LOC( "editor_layer_open_assistant" ).c_str() ) ) {
                mContext.mPanelRegistry.Get<AssistantPanel>()->SetVisible( true );
            }

            if ( mContext.mMcp && mContext.mMcp->IsRunning() ) {
                DrawMcpIndicator( *mContext.mMcp );
            }

            if ( mContext.mEditorState->HasWorkspace() ) {
                DrawPlayAndWorkspaces();
            }
        }

        ImGui::EndChild();
        ImGui::SetCursorScreenPos( { ImGui::GetCursorScreenPos().x, barBottom } );
        ImGui::PopStyleColor();
        ImGui::PopStyleVar( 4 );
    }
}// namespace mikoto::editor
