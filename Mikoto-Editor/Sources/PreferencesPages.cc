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

#include <fmt/format.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/sort.h>

#include <Core/Core.hh>
#include <Core/CVar.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Platform/ActionManager.hh>

#include <Renderer/Core/FrameDebugger.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Scripting/Game/GameSettings.hh>

#include <Text/LocalizationService.hh>

#include <Application/ChoiceCards.hh>
#include <Application/RendererTopics.hh>
#include <Application/SettingsForm.hh>

#include <Layers/EditorMcp.hh>

#include <Panels/EditorCameraPanel.hh>
#include <Panels/PreferencesPanel.hh>
#include <Panels/ViewportPanel.hh>

// The pages of the editor.

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kBoxPadding{ 0.8f };
    static constexpr f32 kBoxRounding{ 0.4f };
    static constexpr f32 kToolbarButtonGap{ 0.6f }; /**< between the longest name and the next one */
    static constexpr f32 kToolbarButtonHeight{ 3.4f };
    static constexpr f32 kDotRadius{ 0.32f };

    // What opens scripts, as the preferences name it; a path names any other program.
    static constexpr cstr kVisualStudio{ "Visual Studio" };

    // Ports below 1024 need administrator rights on most systems.
    static constexpr int kSmallestPort{ 1024 };
    static constexpr int kLargestPort{ 65535 };

    const eastl::array<PreferencesPanel::ToolbarButton, 10> PreferencesPanel::kToolbarButtons{ {
        { "save", "editor_layer_save", ICON_MD_SAVE, &EditorState::ToolbarSettings::mSave },
        { "open", "editor_layer_open", ICON_MD_FOLDER_OPEN, &EditorState::ToolbarSettings::mOpen },
        { "game", "editor_layer_game", ICON_MD_VIDEOGAME_ASSET, &EditorState::ToolbarSettings::mGame },
        { "renderer", "editor_layer_renderer", ICON_MD_TUNE, &EditorState::ToolbarSettings::mRenderer },
        { "stats", "editor_layer_stats", ICON_MD_BAR_CHART, &EditorState::ToolbarSettings::mStats },
        { "preferences", "preferences_title", ICON_MD_SETTINGS, &EditorState::ToolbarSettings::mPreferences },
        { "assistant", "editor_layer_assistant", ICON_MD_AUTO_AWESOME, &EditorState::ToolbarSettings::mAssistant },
        { "play", "viewport_play", ICON_MD_PLAY_ARROW, &EditorState::ToolbarSettings::mPlay },
        { "simulate", "viewport_simulate", ICON_MD_BOLT, &EditorState::ToolbarSettings::mSimulate },
        { "stop", "viewport_stop", ICON_MD_STOP, &EditorState::ToolbarSettings::mStop },
    } };

    // =================================================
    // Appearance

    auto PreferencesPanel::DrawAppearance( SettingsForm &form ) -> void {
        static constexpr SettingRange kTextRange{
            .mMinimum = 0.8f,
            .mMaximum = 1.6f,
        };
        static constexpr SettingRange kConsoleTextRange{
            .mMinimum = 0.8f,
            .mMaximum = 1.2f,
        };
        static constexpr SettingRange kDelayRange{
            .mMaximum = 2.0f,
            .mFormat = "%.2f s",
        };

        ( void )form.Row( "editor_layer_menu_language", text::LocalizationService::Get()->GetCurrentLanguage() == GetStandardLanguage(), nullptr,
            [] { return DrawLanguages(); }, [] { text::LocalizationService::Get()->SetLanguage( GetStandardLanguage() ); } );

        form.Heading( "preferences_theme" );
        form.Value( mTheme == kDefaultTheme, [this] { mTheme = kDefaultTheme; } );
        form.Block( [&] {
            if ( mThemes->DrawSelector( mTheme ) ) {
                form.MarkChanged();
            }
        } );

        form.Heading( "preferences_text" );
        ( void )form.Row( "preferences_ui_font", mFontIndex == 0, nullptr, [this] { return DrawFonts( mFontIndex ); }, [this] { mFontIndex = 0; } );
        ( void )form.Slider( "preferences_text_scale", mTextScale, kDefaultTextScale, kTextRange );
        ( void )form.Switch( "preferences_compact_spacing", mCompact, kDefaultCompactSpacing );

        form.Heading( "preferences_console" );
        ( void )form.Switch( "preferences_console_use_editor_font", mConsoleUseEditorFont, kDefaultConsoleUseEditorFont );
        const auto consoleFont{ GetDefaultConsoleFontIndex() };

        {
            const SettingsForm::Enabled hasOwnFont{ form, !mConsoleUseEditorFont };
            ( void )form.Row( "preferences_console_font", mConsoleFontIndex == consoleFont, nullptr, [this] { return DrawFonts( mConsoleFontIndex ); },
                [&] { mConsoleFontIndex = consoleFont; } );
        }

        ( void )form.Slider( "preferences_console_text_scale", mConsoleTextScale, kDefaultConsoleTextScale, kConsoleTextRange );
        form.Block( [this] { DrawTextSample(); } );

        form.Heading( "preferences_window" );
        auto &color{ mState->mHeaderGradientColor };
        ( void )form.Row( "preferences_header_gradient_color", color == EditorState::kDefaultHeaderGradientColor, nullptr,
            [&] { return ImGui::ColorEdit4( "##Value", &color.x, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreview ); },
            [&] { color = EditorState::kDefaultHeaderGradientColor; } );
        ( void )form.Switch( "preferences_show_date_time", mState->mShowStatusDateTime, true );
        ( void )form.Switch( "preferences_show_notices", mState->mShowsNotices, true, "preferences_show_notices_help" );
        ( void )form.Slider( "preferences_tooltip_delay", mTooltipDelay, kDefaultTooltipDelay, kDelayRange );
    }

    auto PreferencesPanel::GetStandardLanguage() -> text::ISOLanguage {
        return text::InferIso( core::CVarRegistry::Get()->GetValue<eastl::string>( "language_iso", "en-us" ) );
    }

    auto PreferencesPanel::DrawLanguages() -> bool {
        static constexpr eastl::array kLanguages{
            text::ISOLanguage::EN_US,
            text::ISOLanguage::EN_GB,
            text::ISOLanguage::ES_ES,
            text::ISOLanguage::JA_JP,
            text::ISOLanguage::ZH_CN,
        };

        auto &service{ text::LocalizationService::Get() };
        const auto current{ service.GetCurrentLanguage() };

        if ( !imgui::widget::BeginDropdown( "##Value", text::GetIsoName( current ).data() ) ) {
            return false;
        }

        for ( const auto language: kLanguages ) {
            if ( ImGui::Selectable( text::GetIsoName( language ).data(), language == current ) ) {
                service.SetLanguage( language );
            }
        }

        ImGui::EndCombo();
        return service.GetCurrentLanguage() != current;
    }

    auto PreferencesPanel::GetDefaultConsoleFontIndex() const -> usize {
        // By family, so the list can change its order.
        const auto font{ eastl::find_if( mFontChoices.begin(), mFontChoices.end(), []( const auto &choice ) { return choice.mFamily == kDefaultConsoleFontFamily; } ) };
        return font == mFontChoices.end() ? 0 : as<usize>( font - mFontChoices.begin() );
    }

    auto PreferencesPanel::LoadSystemFonts() -> void {
        if ( mSystemFontsLoaded ) {
            return;
        }

        auto installed{ platform::GetInstalledFontFamilies() };
        eastl::sort( installed.begin(), installed.end(), []( const auto &left, const auto &right ) { return left.mFamily < right.mFamily; } );

        for ( auto &family: installed ) {
            const bool isKnown{ eastl::any_of( mFontChoices.begin(), mFontChoices.end(), [&]( const auto &choice ) { return choice.mFamily == family.mFamily; } ) };

            if ( !isKnown ) {
                mFontChoices.push_back( eastl::move( family ) );
            }
        }

        mSystemFontsLoaded = true;
    }

    auto PreferencesPanel::DrawFonts( usize &index ) -> bool {
        if ( !imgui::widget::BeginDropdown( "##Value", mFontChoices[index].mFamily.c_str(), ImGuiComboFlags_HeightLarge ) ) {
            return false;
        }

        if ( ImGui::IsWindowAppearing() ) {
            mFontFilter.Clear();
        }

        imgui::widget::SearchFilter( "##FontFilter", mFontFilter, MKT_LOC( "preferences_search_filter" ), -1.0f );
        const auto before{ index };
        const auto drawFonts{ [&]( const usize first, const usize end ) {
            for ( usize font{ first }; font < end; ++font ) {
                const auto &family{ mFontChoices[font].mFamily };

                if ( mFontFilter.PassFilter( family.c_str() ) && ImGui::Selectable( family.c_str(), font == before ) ) {
                    index = font;
                }
            }
        } };

        drawFonts( 0, mBundledFontCount );

#if defined( MIKOTO_PLATFORM_WINDOWS )
        if ( !mSystemFontsLoaded && ImGui::Button( MKT_LOC( "preferences_show_system_fonts" ).c_str() ) ) {
            LoadSystemFonts();
        }

        if ( mSystemFontsLoaded && mBundledFontCount == mFontChoices.size() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "preferences_system_fonts_unavailable" ).c_str() );
        }
        else if ( mSystemFontsLoaded ) {
            ImGui::SeparatorText( MKT_LOC( "preferences_system_fonts" ).c_str() );
            drawFonts( mBundledFontCount, mFontChoices.size() );
        }
#endif

        ImGui::EndCombo();
        return index != before;
    }

    // A line as the console writes it, so its font can be judged from here.
    auto PreferencesPanel::DrawTextSample() const -> void {
        const auto padding{ ImGui::GetFontSize() * kBoxPadding };

        if ( imgui::widget::BeginStrip( "Sample", {}, { padding, padding }, ImGuiChildFlags_AutoResizeY ) ) {
            const auto font{ imgui::ImGuiService::GetPtr()->PushConsoleFont() };
            ImGui::TextWrapped( "%s", MKT_LOC( "preferences_console_sample" ).c_str() );
        }

        ImGui::EndChild();
    }

    // =================================================
    // Toolbars

    auto PreferencesPanel::DrawToolbars( SettingsForm &form ) -> void {
        const EditorState::ToolbarSettings standardButtons{};
        const EditorState::ViewSettings standardView{};
        auto &buttons{ mState->mToolbarSettings };

        form.Heading( "preferences_main_toolbar" );
        form.Value( eastl::all_of( kToolbarButtons.begin(), kToolbarButtons.end(), [&]( const ToolbarButton &button ) {
            return buttons.*button.mIsShown == standardButtons.*button.mIsShown;
        } ), [&] { buttons = standardButtons; } );
        form.Block( [&] {
            if ( DrawToolbarButtons() ) {
                form.MarkChanged();
            }
        } );
        form.Note( MKT_LOC( "preferences_main_toolbar_help" ) );

        mViewportPanel->DrawToolbarSettings( form );
        ( void )form.Switch( "preferences_utility_toolbar", mUtilityOverlay, true );
        ( void )form.Switch( "preferences_viewport_settings_button", mState->mViewSettings.mShowSettingsButton, standardView.mShowSettingsButton );
        ( void )form.Switch( "preferences_performance_overlay", mPerformanceOverlay, false );
    }

    // The toolbar as it looks: a click shows or hides a button.
    auto PreferencesPanel::DrawToolbarButtons() -> bool {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        f32 widest{};

        for ( const auto &button: kToolbarButtons ) {
            widest = glm::max( widest, ImGui::CalcTextSize( MKT_LOC( button.mNameKey ).c_str() ).x );
        }

        const auto columns{ glm::clamp( as<usize>( width / ( widest + fontSize * kToolbarButtonGap ) ), usize{ 1 }, kToolbarButtons.size() ) };
        const auto rows{ ( kToolbarButtons.size() + columns - 1 ) / columns };
        const ImVec2 size{ width / as<f32>( columns ), fontSize * kToolbarButtonHeight };
        const auto origin{ ImGui::GetCursorScreenPos() };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( origin, { origin.x + width, origin.y + size.y * as<f32>( rows ) }, ImGui::GetColorU32( ImGuiCol_FrameBg ), fontSize * kBoxRounding );
        bool hasChanged{};

        for ( usize index{}; index < kToolbarButtons.size(); ++index ) {
            const auto &button{ kToolbarButtons[index] };
            auto &isShown{ mState->mToolbarSettings.*button.mIsShown };
            const ImVec2 minimum{ origin.x + size.x * as<f32>( index % columns ), origin.y + size.y * as<f32>( index / columns ) };
            const ImVec2 maximum{ minimum.x + size.x, minimum.y + size.y };
            ImGui::SetCursorScreenPos( minimum );

            if ( ImGui::InvisibleButton( button.mKey, size, ImGuiButtonFlags_EnableNav ) ) {
                isShown = !isShown;
                hasChanged = true;
            }

            if ( ImGui::IsItemHovered() ) {
                draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_ButtonHovered ), fontSize * kBoxRounding );
            }

            imgui::SetCursorHandOnLastItemHovered();

            // Hidden ones are quiet and struck out.
            const auto &name{ MKT_LOC( button.mNameKey ) };
            const auto nameWidth{ ImGui::CalcTextSize( name.c_str() ).x };
            const auto middle{ minimum.y + size.y * 0.5f };
            const ImVec2 text{ minimum.x + glm::max( ( size.x - nameWidth ) * 0.5f, 0.0f ), middle };
            const auto color{ ImGui::GetColorU32( isShown ? ImGuiCol_Text : ImGuiCol_TextDisabled ) };
            ImGui::PushStyleColor( ImGuiCol_Text, color );
            imgui::widget::DrawCenteredIcon( button.mIcon, { minimum.x, minimum.y + fontSize * 0.3f }, { maximum.x, middle } );
            ImGui::PopStyleColor();
            draw->PushClipRect( minimum, maximum, true );
            draw->AddText( text, color, name.c_str() );

            if ( !isShown ) {
                const auto line{ middle + ImGui::GetTextLineHeight() * 0.55f };
                draw->AddLine( { text.x, line }, { text.x + nameWidth, line }, color );
            }

            draw->PopClipRect();
        }

        return hasChanged;
    }

    // =================================================
    // Viewport

    auto PreferencesPanel::DrawViewport( SettingsForm &form ) -> void {
        mViewportPanel->DrawSceneSettings( form );
        form.Heading( "hierarchy_camera" );

        if ( form.Action( "preferences_camera", "preferences_camera_settings", "preferences_camera_help" ) ) {
            mCameraPanel->SetVisible( true );
        }
    }

    // =================================================
    // Rendering

    /** A graphics API that the editor can run with here, as app-config.toml names it. */
    struct GraphicsApiChoice {
        cstr mName{};
        renderer::rhi::GraphicsAPI mApi{};
    };

    static constexpr eastl::array kGraphicsApis{
        GraphicsApiChoice{ "vulkan", renderer::rhi::GraphicsAPI::eVulkan },
#if defined( MIKOTO_PLATFORM_WINDOWS )
        GraphicsApiChoice{ "d3d12", renderer::rhi::GraphicsAPI::eD3D12 },
        GraphicsApiChoice{ "d3d11", renderer::rhi::GraphicsAPI::eD3D11 },
#endif
        GraphicsApiChoice{ "opengl", renderer::rhi::GraphicsAPI::eOpenGL },
        GraphicsApiChoice{ "opengles", renderer::rhi::GraphicsAPI::eOpenGLES },
    };

    // app-config.toml may name an API that doesn't exist.
    MKT_NODISCARD static auto GetApiName( const renderer::rhi::GraphicsAPI api ) -> cstr {
        const auto *name{ renderer::rhi::GetGraphicsApiName( api ) };
        return name ? name : "-";
    }

    auto PreferencesPanel::DrawGraphicsApis( const renderer::rhi::GraphicsAPI picked ) -> bool {
        if ( !imgui::widget::BeginDropdown( "##Value", GetApiName( picked ) ) ) {
            return false;
        }

        bool hasChanged{};

        for ( const auto &choice: kGraphicsApis ) {
            if ( ImGui::Selectable( GetApiName( choice.mApi ), choice.mApi == picked ) ) {
                mGraphicsApi = choice.mName;
                hasChanged = true;
            }
        }

        ImGui::EndCombo();
        return hasChanged;
    }

    auto PreferencesPanel::DrawApiRestart( SettingsForm &form, const renderer::rhi::GraphicsAPI wanted ) -> bool {
        // The device is made once, when the editor starts.
        const auto running{ renderer::RenderSystem::Get()->GetActiveGraphicsApi() };

        if ( !form.IsDrawing() || wanted == running ) {
            return false;
        }

        form.Warning( string::Format( fmt::runtime( MKT_LOC( "preferences_graphics_api_waits" ).c_str() ),
            GetApiName( running ), GetApiName( wanted ) ) );

        if ( !form.Action( "preferences_restart", "preferences_restart_now", "preferences_restart_help" ) ) {
            return false;
        }

        SaveChanges();
        return true;
    }

    MKT_NODISCARD static auto GetQualityName( const renderer::RenderQuality quality ) -> eastl::string {
        static constexpr eastl::array<cstr, 5> kKeys{ "quality_low", "quality_medium", "quality_high", "quality_ultra", "quality_custom" };
        return MKT_LOC( kKeys[static_cast<usize>( quality )] );
    }

    // Custom is what comes out of other settings, so it can't be picked.
    static auto DrawQualities( renderer::RenderQuality &quality ) -> bool {
        using renderer::RenderQuality;

        if ( !imgui::widget::BeginDropdown( "##Value", GetQualityName( quality ).c_str() ) ) {
            return false;
        }

        bool hasChanged{};

        for ( const auto choice: { RenderQuality::eLow, RenderQuality::eMedium, RenderQuality::eHigh, RenderQuality::eUltra } ) {
            if ( ImGui::Selectable( GetQualityName( choice ).c_str(), choice == quality ) ) {
                quality = choice;
                hasChanged = true;
            }
        }

        ImGui::EndCombo();
        return hasChanged;
    }

    auto PreferencesPanel::DrawRendering( SettingsForm &form ) -> void {
        const auto configured{ core::CVarRegistry::Get()->GetValue<eastl::string>( "renderer.api", kGraphicsApis.front().mName ) };
        const auto picked{ renderer::rhi::InferAPI( mGraphicsApi.empty() ? configured : mGraphicsApi ) };

        // The open project's own comes first, as whoever looks for one of the two should see both. It belongs to the
        // project's Renderer page, which finds it in a search and brings back its standard value.
        if ( mState->mHasProject && form.IsDrawing() && !form.IsSearching() ) {
            DrawProjectApi( form );
        }

        if ( mState->mHasProject && mState->mEditorRenderer ) {
            using renderer::RenderQuality;
            auto quality{ mState->mEditorRenderer->GetQuality().GetPreset( scripting::GameSettings::IsRayTracingSupported() ) };

            // The project's settings, which the Renderer panel shows one by one.
            if ( form.Row( "renderer_quality", quality == RenderQuality::eMedium, "preferences_quality_help",
                     [&quality] { return DrawQualities( quality ); }, [&quality] { quality = RenderQuality::eMedium; } ) ) {
                auto settings{ mState->mEditorRenderer->GetSettings() };
                settings.mQuality = renderer::QualityDescription::GetPresetDescription( quality );
                ApplyRendererSettings( *mState, settings );
            }
        }

        ( void )form.Row( "preferences_editor_api", mGraphicsApi.empty(), "preferences_graphics_api_help",
            [&] { return DrawGraphicsApis( picked ); }, [this] { mGraphicsApi.clear(); } );

        const auto &commands{ mState->mCommands };

        // With one of its own, the project says what the editor should run with, and offers to start again itself.
        if ( const auto api{ commands.mGetProjectGraphicsApi ? commands.mGetProjectGraphicsApi() : eastl::nullopt } ) {
            form.Note( string::Format( fmt::runtime( MKT_LOC( "preferences_project_uses_api" ).c_str() ), GetApiName( *api ) ) );
        }
        else if ( DrawApiRestart( form, picked ) && commands.mRestart ) {
            commands.mRestart( renderer::FrameDebuggerType::eNone, {} );
        }

        form.List( "preferences_project_api", mState->mProjectApiAnswer, ProjectApiAnswer::eAsk, "preferences_project_api_options", "preferences_project_api_help" );
        ( void )form.Switch( "preferences_vertical_sync", mVsync, true );
    }

    // =================================================
    // Shortcuts

    struct ShortcutGroup {
        cstr mName{};
        eastl::span<const cstr> mShortcuts{}; /**< by the names they are bound with */
    };

    // The keys as caps, from "Ctrl+Shift+S".
    static auto DrawKeyCaps( const eastl::string &shortcut ) -> void {
        const auto &style{ ImGui::GetStyle() };
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto height{ ImGui::GetTextLineHeight() + style.FramePadding.y * 2.0f };

        for ( usize start{}; start < shortcut.size(); ) {
            // The key itself may be a plus.
            const auto plus{ shortcut.find( '+', start + 1 ) };
            const auto end{ plus == eastl::string::npos ? shortcut.size() : plus };
            const auto key{ shortcut.substr( start, end - start ) };
            const auto minimum{ ImGui::GetCursorScreenPos() };
            const auto width{ glm::max( ImGui::CalcTextSize( key.c_str() ).x + style.FramePadding.x * 2.0f, height ) };
            draw->AddRectFilled( minimum, { minimum.x + width, minimum.y + height }, ImGui::GetColorU32( ImGuiCol_FrameBg ), style.FrameRounding );
            draw->AddText( { minimum.x + ( width - ImGui::CalcTextSize( key.c_str() ).x ) * 0.5f, minimum.y + style.FramePadding.y }, ImGui::GetColorU32( ImGuiCol_Text ), key.c_str() );
            ImGui::Dummy( { width, height } );
            start = end + 1;

            if ( start < shortcut.size() ) {
                ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
            }
        }
    }

    auto PreferencesPanel::DrawShortcuts( SettingsForm &form ) -> void {
        static constexpr cstr kFiles[]{
            "editor_layer_new_project", "editor_layer_open_project", "editor_layer_save_project",
            "editor_layer_new_scene", "editor_layer_open_scene", "editor_layer_save_scene", "editor_layer_save_scene_as",
        };
        static constexpr cstr kEditing[]{
            "shortcut_undo", "shortcut_redo", "shortcut_redo_alternate", "editor_layer_cut", "editor_layer_copy", "editor_layer_paste",
            "shortcut_duplicate_selection", "shortcut_delete_selection", "editor_layer_select_all", "hierarchy_empty_object",
        };
        static constexpr cstr kGizmos[]{
            "shortcut_gizmo_translate", "shortcut_gizmo_rotate", "shortcut_gizmo_scale", "shortcut_gizmo_universal",
        };
        static constexpr cstr kWindows[]{
            "editor_layer_console", "editor_layer_stats", "gpu_profiler_title", "shortcut_gpu_overlay",
            "shortcut_toggle_viewport_fullscreen", "shortcut_toggle_game_fullscreen", "editor_layer_display_imgui_debug_info",
        };
        static constexpr ShortcutGroup kGroups[]{
            { "preferences_shortcuts_files", kFiles },
            { "preferences_shortcuts_editing", kEditing },
            { "preferences_shortcuts_gizmos", kGizmos },
            { "preferences_shortcuts_windows", kWindows },
        };

        if ( !mActionManager || !form.IsDrawing() ) {
            return;
        }

        eastl::vector<eastl::pair<eastl::string, eastl::string>> bindings{}; // what they do, then the keys

        for ( const auto &[shortcut, binding]: mActionManager->GetBindings() ) {
            if ( !binding.mDescription.empty() ) {
                bindings.emplace_back( binding.mDescription, shortcut.GetName() );
            }
        }

        const auto draw{ [&]( const eastl::pair<eastl::string, eastl::string> &binding ) {
            ( void )form.Row( binding.first.c_str(), true, nullptr, [&] {
                DrawKeyCaps( binding.second );
                return false;
            }, [] {} );
        } };

        for ( const auto &group: kGroups ) {
            form.Heading( group.mName );

            for ( const auto name: group.mShortcuts ) {
                const auto binding{ eastl::find_if( bindings.begin(), bindings.end(), [&]( const auto &candidate ) { return candidate.first == name; } ) };

                if ( binding != bindings.end() ) {
                    draw( *binding );
                    bindings.erase( binding );
                }
            }
        }

        // What no group names.
        form.Heading( "preferences_shortcuts_other" );
        eastl::sort( bindings.begin(), bindings.end() );
        eastl::for_each( bindings.begin(), bindings.end(), draw );
    }

    // =================================================
    // Script editor

    auto PreferencesPanel::DrawScriptEditor( SettingsForm &form ) -> void {
        auto &editor{ mState->mExternalEditor };
        form.Value( editor.IsEmpty(), [&] { editor = filesystem::Path{}; } );
        form.Block( [&] {
            if ( DrawScriptEditors() ) {
                form.MarkChanged();
            }
        } );

        ( void )form.Switch( "preferences_script_workspace", mState->mOpensScriptWorkspace, false, "preferences_script_workspace_help" );

        // VS Code and its like use the editor's debugger.
        auto &debugger{ mState->mDebuggerSettings };
        ( void )form.Switch( "preferences_debugger_serves", debugger.mServesEditors, false, "preferences_debugger_serves_help" );
        ( void )form.Row( "preferences_debugger_port", debugger.mPort == debugger.kDefaultPort, "preferences_debugger_port_help", [&] {
            int port{ debugger.mPort };

            if ( !ImGui::InputInt( "##Value", &port, 0 ) ) {
                return false;
            }

            debugger.mPort = as<u16>( glm::clamp( port, kSmallestPort, kLargestPort ) );
            return true;
        }, [&] { debugger.mPort = debugger.kDefaultPort; } );

        const SettingsForm::Enabled hasScripts{ form, mState->mHasProject && !mState->mScriptSolution.IsEmpty() };

        if ( form.Action( "preferences_script_project", "preferences_open_script_project" ) && !filesystem::OpenInTextEditor( mState->mScriptSolution, editor ) ) {
            mProblem = MKT_LOC( "preferences_script_project_open_failed" );
        }
    }

    auto PreferencesPanel::DrawScriptEditors() -> bool {
        static constexpr ChoiceCardLayout kLayout{
            .mPictureSize = 3.0f,
            .mIsBeside = true,
        };

        const auto makeIcon{ []( const cstr icon ) -> ChoiceCard::DrawPicture {
            return [icon]( ImDrawList &, const ImVec2 &minimum, const ImVec2 &maximum ) { imgui::widget::DrawCenteredIcon( icon, minimum, maximum ); };
        } };

        auto &editor{ mState->mExternalEditor };
        const eastl::string_view current{ editor.GetC_Str() };
        const auto fileName{ current.substr( current.find_last_of( "/\\" ) + 1 ) };
        const bool isOther{ !current.empty() && current != kVisualStudio };
        const eastl::string note{ isOther ? eastl::string{ fileName } : MKT_LOC( "preferences_choose_editor" ) };
        eastl::fixed_vector<ChoiceCard, 3> cards{};
        cards.push_back( {
            .mName = "VS Code",
            .mNote = MKT_LOC( "preferences_default_editor" ).c_str(),
            .mPicture = makeIcon( ICON_MD_CODE ),
        } );
#if defined( MIKOTO_PLATFORM_WINDOWS )
        const auto studio{ cards.size() };
        cards.push_back( {
            .mName = "Visual Studio",
            .mNote = MKT_LOC( "preferences_visual_studio_note" ).c_str(),
            .mPicture = makeIcon( ICON_MD_WEB_ASSET ),
        } );
#endif
        const auto other{ cards.size() };
        cards.push_back( {
            .mName = MKT_LOC( "preferences_other_editor" ).c_str(),
            .mNote = note.c_str(),
            .mHelp = isOther ? editor.GetC_Str() : nullptr,
            .mPicture = makeIcon( ICON_MD_FOLDER_OPEN ),
        } );

        usize selected{ isOther ? other : usize{} };
#if defined( MIKOTO_PLATFORM_WINDOWS )
        selected = current == kVisualStudio ? studio : selected;
#endif
        // Pressing the picked one again chooses another file.
        const bool isPressed{ DrawChoiceCards( "Editors", cards, kLayout, selected ) || ( isOther && ImGui::IsItemClicked() ) };

        if ( !isPressed ) {
            return false;
        }

        if ( selected == other ) {
            const auto file{ filesystem::OpenFileDialog( {} ) };

            if ( file.IsEmpty() ) {
                return false;
            }

            editor = file;
            return true;
        }

        editor = selected == 0 ? filesystem::Path{} : filesystem::Path{ kVisualStudio };
        return true;
    }

    // =================================================
    // Assistant

    auto PreferencesPanel::DrawAssistant( SettingsForm &form ) -> void {
        auto &settings{ mState->mMcpSettings };
        const mcp::McpSettings standard{};
        form.Heading( "preferences_mcp_server" );
        form.Block( [this] { DrawServer(); } );
        ( void )form.Switch( "preferences_mcp_auto_start", settings.mAutoStart, standard.mAutoStart );
        ( void )form.Row( "preferences_mcp_port", settings.mPort == standard.mPort, "preferences_mcp_port_help", [&] {
            int port{ settings.mPort };

            if ( !ImGui::InputInt( "##Value", &port, 0 ) ) {
                return false;
            }

            settings.mPort = as<u16>( glm::clamp( port, kSmallestPort, kLargestPort ) );
            return true;
        }, [&] { settings.mPort = standard.mPort; } );
        ( void )form.Switch( "preferences_mcp_read_only", settings.mReadOnly, standard.mReadOnly, "preferences_mcp_tools_help" );
        ( void )form.Switch( "preferences_mcp_allow_code", settings.mAllowCode, standard.mAllowCode, "preferences_mcp_allow_code_help" );
        ( void )form.Switch( "preferences_mcp_tool_search", settings.mToolSearch, standard.mToolSearch, "preferences_mcp_tool_search_help" );

        if ( !mMcp ) {
            return;
        }

        form.Heading( "preferences_mcp_tools" );
        form.Value( settings.mDisabledTools.empty(), [&] { settings.mDisabledTools.clear(); } );
        form.Block( [&] {
            if ( DrawAssistantTools() ) {
                form.MarkChanged();
            }
        } );
    }

    // Starting and stopping happens at once and isn't a preference.
    auto PreferencesPanel::DrawServer() -> void {
        if ( !mMcp ) {
            return;
        }

        const auto fontSize{ ImGui::GetFontSize() };
        const auto padding{ fontSize * kBoxPadding };

        if ( imgui::widget::BeginStrip( "Server", {}, { padding, padding }, ImGuiChildFlags_AutoResizeY ) ) {
            const bool isRunning{ mMcp->IsRunning() };
            const auto &action{ MKT_LOC( isRunning ? "preferences_mcp_stop" : "preferences_mcp_start" ) };
            const auto buttonWidth{ ImGui::CalcTextSize( action.c_str() ).x + ImGui::GetStyle().FramePadding.x * 4.0f };
            const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };
            const auto start{ ImGui::GetCursorScreenPos() };
            const auto color{ isRunning ? imgui::GetColorU32( imgui::ThemeColor::eSuccess ) : ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
            ImGui::GetWindowDrawList()->AddCircleFilled( { start.x + fontSize * kDotRadius, start.y + ImGui::GetFrameHeight() * 0.5f }, fontSize * kDotRadius, color );
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + fontSize );
            ImGui::AlignTextToFramePadding();
            const auto state{ isRunning ? string::Format( fmt::runtime( MKT_LOC( "preferences_mcp_running_at" ).c_str() ), mMcp->GetEndpoint().c_str() )
                                        : MKT_LOC( "preferences_mcp_stopped_note" ) };
            ImGui::PushTextWrapPos( end - buttonWidth - ImGui::GetStyle().ItemSpacing.x );
            ImGui::TextUnformatted( state.c_str() );
            ImGui::PopTextWrapPos();
            ImGui::SameLine( end - buttonWidth );

            if ( ImGui::Button( action.c_str(), { buttonWidth, 0.0f } ) ) {
                if ( isRunning ) {
                    mMcp->Stop();
                }
                else if ( !mMcp->Start() ) {
                    mProblem = MKT_LOC( "preferences_mcp_start_failed" );
                }
            }
        }

        ImGui::EndChild();
    }

    // A switch at the right end of a row that has two columns.
    static auto DrawSwitchAtEnd( bool &value ) -> bool {
        ImGui::TableNextColumn();
        return imgui::widget::ToggleSwitch( "##Allowed", value );
    }

    // Groups in the order their first tool registered; each opens to its tools.
    auto PreferencesPanel::DrawAssistantTools() -> bool {
        const auto tools{ mMcp->GetCatalog().GetTools() };
        auto &disabled{ mState->mMcpSettings.mDisabledTools };
        const auto isAllowed{ [&]( const auto &tool ) { return eastl::find( disabled.begin(), disabled.end(), tool.mName ) == disabled.end(); } };
        const auto allow{ [&]( const auto &tool, const bool isOn ) {
            const auto entry{ eastl::find( disabled.begin(), disabled.end(), tool.mName ) };

            if ( isOn && entry != disabled.end() ) {
                disabled.erase( entry );
            }
            else if ( !isOn && entry == disabled.end() ) {
                disabled.push_back( tool.mName );
            }
        } };

        eastl::vector<std::string_view> groups{};

        for ( const auto &tool: tools ) {
            if ( eastl::find( groups.begin(), groups.end(), std::string_view{ tool.mGroup } ) == groups.end() ) {
                groups.push_back( tool.mGroup );
            }
        }

        if ( !ImGui::BeginTable( "Tools", 2, ImGuiTableFlags_NoSavedSettings ) ) {
            return false;
        }

        ImGui::TableSetupColumn( "Name", ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( "Allowed", ImGuiTableColumnFlags_WidthFixed, imgui::widget::GetToggleSwitchWidth() );
        bool hasChanged{};

        for ( const auto group: groups ) {
            usize count{};
            usize allowed{};

            for ( const auto &tool: tools ) {
                if ( tool.mGroup == group ) {
                    ++count;
                    allowed += isAllowed( tool ) ? 1 : 0;
                }
            }

            ImGui::PushID( group.data(), group.data() + group.size() );
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            const bool isOpen{ ImGui::TreeNodeEx( "##Group", ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth, "%.*s", as<int>( group.size() ), group.data() ) };
            ImGui::SameLine();
            ImGui::TextDisabled( "%s", string::Format( "{} / {}", allowed, count ).c_str() );

            if ( bool isOn{ allowed > 0 }; DrawSwitchAtEnd( isOn ) ) {
                for ( const auto &tool: tools ) {
                    if ( tool.mGroup == group ) {
                        allow( tool, isOn );
                    }
                }

                hasChanged = true;
            }

            for ( const auto &tool: tools ) {
                if ( !isOpen || tool.mGroup != group ) {
                    continue;
                }

                ImGui::PushID( tool.mName.c_str() );
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Indent();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( tool.mName.c_str() );
                imgui::widget::TooltipText( { tool.mDescription.data(), tool.mDescription.size() } );
                ImGui::Unindent();

                if ( bool isOn{ isAllowed( tool ) }; DrawSwitchAtEnd( isOn ) ) {
                    allow( tool, isOn );
                    hasChanged = true;
                }

                ImGui::PopID();
            }

            ImGui::PopID();
        }

        ImGui::EndTable();
        return hasChanged;
    }

    // =================================================
    // Storage

    auto PreferencesPanel::DrawStorage( SettingsForm &form ) -> void {
        static constexpr SettingRange kAutoSaveRange{
            .mMinimum = EditorState::AutoSaveSettings::kFewestMinutes,
            .mMaximum = EditorState::AutoSaveSettings::kMostMinutes,
            .mFormat = "%.0f min",
        };

        auto &autoSave{ mState->mAutoSave };
        ( void )form.Switch( "preferences_auto_save", autoSave.mIsEnabled, EditorState::AutoSaveSettings{}.mIsEnabled, "preferences_auto_save_help" );

        {
            const SettingsForm::Enabled isSaving{ form, autoSave.mIsEnabled };
            ( void )form.Slider( "preferences_auto_save_minutes", autoSave.mMinutes, EditorState::AutoSaveSettings{}.mMinutes, kAutoSaveRange );
        }

        form.List( "preferences_dropped_files", mState->mFileDropAnswer, FileDropAnswer::eAsk, "preferences_dropped_files_options", "preferences_dropped_files_help" );
        mCache.Draw( form, mState->mCacheLimitGigabytes, mState->mImportMemoryGigabytes );
    }

}// namespace mikoto::editor
