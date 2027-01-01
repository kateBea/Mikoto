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

#include <sstream>
#include <string_view>
#include <utility>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#define TOML_EXCEPTIONS 0
#include <toml++/toml.hpp>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Types.hh>

#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/TextEditor.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Panels/PreferencesPanel.hh>

// The file of the preferences.

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr usize kBytesPerMegabyte{ 1024 * 1024 };

    // A switch of the viewport's settings, and its key in the preferences file.
    struct ViewSwitchPreference {
        core::cstr mKey{};
        bool EditorState::ViewSettings::*mValue{};
    };

    static constexpr eastl::array<ViewSwitchPreference, 17> kViewSwitchPreferences{ {
        { "show_settings_button", &EditorState::ViewSettings::mShowSettingsButton },
        { "show_play_controls", &EditorState::ViewSettings::mShowViewportControls },
        { "show_icons", &EditorState::ViewSettings::mShowIcons },
        { "show_gizmos", &EditorState::ViewSettings::mShowGizmos },
        { "show_gizmos_in_play_mode", &EditorState::ViewSettings::mShowGizmosInPlayMode },
        { "universal_gizmo", &EditorState::ViewSettings::mAllowUniversalGizmo },
        { "show_grid", &EditorState::ViewSettings::mShowGrid },
        { "show_bounds", &EditorState::ViewSettings::mShowBounds },
        { "show_audio_listeners", &EditorState::ViewSettings::mShowAudioListeners },
        { "show_navigation", &EditorState::ViewSettings::mShowNavigation },
        { "show_audio_listener_names", &EditorState::ViewSettings::mShowAudioListenerNames },
        { "show_selected_wireframe", &EditorState::ViewSettings::mShowSelectedWireframe },
        { "show_camera_frustums", &EditorState::ViewSettings::mShowCameraFrustums },
        { "show_point_light_ranges", &EditorState::ViewSettings::mShowPointLightRanges },
        { "show_spot_light_ranges", &EditorState::ViewSettings::mShowSpotLightRanges },
        { "volumes_selected_only", &EditorState::ViewSettings::mCameraLightVolumesSelectedOnly },
        { "select_root", &EditorState::ViewSettings::mSelectRoot },
    } };

    // A language as the file names it.
    MKT_NODISCARD static auto GetLocale( const text::ISOLanguage language ) -> cstr {
        using enum text::ISOLanguage;

        switch ( language ) {
            case ES_ES: return "es-es";
            case EN_GB: return "en-gb";
            case JA_JP: return "ja-jp";
            case ZH_CN: return "zh-cn";
            case EN_US: break;
        }

        return "en-us";
    }

    // Ports below 1024 need administrator rights on most systems.
    static constexpr int kMinMcpPort{ 1024 };
    static constexpr int kMaxMcpPort{ 65535 };

    static auto ApplyMcpSettings( const toml::node_view<const toml::node> node, mcp::McpSettings &settings ) -> void {
        const mcp::McpSettings defaults{};
        settings.mAutoStart = node["auto_start"].value_or( defaults.mAutoStart );
        settings.mPort = static_cast<core::u16>( glm::clamp( node["port"].value_or( static_cast<int>( defaults.mPort ) ), kMinMcpPort, kMaxMcpPort ) );
        settings.mReadOnly = node["read_only"].value_or( defaults.mReadOnly );
        settings.mAllowCode = node["allow_code"].value_or( defaults.mAllowCode );
        settings.mToolSearch = node["tool_search"].value_or( defaults.mToolSearch );
        settings.mDisabledTools.clear();

        if ( const auto *disabled{ node["disabled_tools"].as_array() } ) {
            for ( const auto &tool: *disabled ) {
                if ( const auto name{ tool.value<std::string>() } ) {
                    settings.mDisabledTools.push_back( *name );
                }
            }
        }

        settings.mAgentCommands.clear();

        if ( const auto *commands{ node["agent_commands"].as_table() } ) {
            for ( const auto &[agent, command]: *commands ) {
                if ( const auto line{ command.value<std::string>() } ) {
                    settings.mAgentCommands.emplace_back( std::string{ agent.str() }, *line );
                }
            }
        }
    }

    static auto CaptureMcpSettings( const mcp::McpSettings &settings ) -> toml::table {
        toml::array disabled{};

        for ( const auto &tool: settings.mDisabledTools ) {
            disabled.push_back( tool );
        }

        toml::table commands{};

        for ( const auto &[agent, command]: settings.mAgentCommands ) {
            commands.insert( agent, command );
        }

        return toml::table{
            { "agent_commands", std::move( commands ) },
            { "auto_start", settings.mAutoStart },
            { "port", static_cast<int>( settings.mPort ) },
            { "read_only", settings.mReadOnly },
            { "allow_code", settings.mAllowCode },
            { "tool_search", settings.mToolSearch },
            { "disabled_tools", std::move( disabled ) },
        };
    }

    auto PreferencesPanel::Load() -> void {
        if ( !filesystem::IsRegularFile( mPath ) ) {
            return;
        }

        const auto result{ toml::parse_file( mPath.GetC_Str() ) };

        if ( result.failed() ) {
            mProblem = MKT_LOC( "preferences_invalid_file" );
            return;
        }

        std::ostringstream text;
        text << result.table();
        const auto contents{ text.str() };

        if ( !ApplyText( eastl::string_view{ contents.data(), contents.size() } ) ) {
            mProblem = MKT_LOC( "preferences_invalid_file" );
        }
    }

    auto PreferencesPanel::ApplyText( eastl::string_view text ) -> bool {
        const auto result{ toml::parse( std::string_view{ text.data(), text.size() } ) };

        if ( result.failed() ) {
            return false;
        }

        const auto &table{ result.table() };
        mTheme = table["appearance"]["theme"].value_or( std::string{ kDefaultTheme } ).c_str();

        const auto family{ table["appearance"]["font_family"].value_or( std::string_view{ "" } ) };
        if ( !family.empty() ) {
            const auto matchesFamily = [&]( const auto &choice ) {
                return eastl::string_view{ choice.mFamily } == eastl::string_view{ family.data(), family.size() };
            };
            auto font{ eastl::find_if( mFontChoices.begin(), mFontChoices.end(), matchesFamily ) };

            // A saved system selection needs its local font file before the first switch.
            if ( font == mFontChoices.end() ) {
                LoadSystemFonts();
                font = eastl::find_if( mFontChoices.begin() + mBundledFontCount, mFontChoices.end(), matchesFamily );
            }

            if ( font != mFontChoices.end() ) {
                mFontIndex = core::as<core::usize>( font - mFontChoices.begin() );
            }
        }

        mConsoleUseEditorFont = table["appearance"]["console_use_editor_font"].value_or( kDefaultConsoleUseEditorFont );
        mConsoleTextScale = glm::clamp( table["appearance"]["console_text_scale"].value_or( kDefaultConsoleTextScale ), 0.8f, 1.2f );
        const auto consoleFamily{ table["appearance"]["console_font_family"].value_or( std::string_view{ kDefaultConsoleFontFamily } ) };
        if ( !consoleFamily.empty() ) {
            const auto matchesFamily{ [&]( const auto &choice ) {
                return eastl::string_view{ choice.mFamily } == eastl::string_view{ consoleFamily.data(), consoleFamily.size() };
            } };
            auto font{ eastl::find_if( mFontChoices.begin(), mFontChoices.end(), matchesFamily ) };
            if ( font == mFontChoices.end() ) {
                LoadSystemFonts();
                font = eastl::find_if( mFontChoices.begin(), mFontChoices.end(), matchesFamily );
            }
            if ( font != mFontChoices.end() ) {
                mConsoleFontIndex = core::as<core::usize>( font - mFontChoices.begin() );
            }
        }

        mTextScale = table["appearance"]["text_scale"].value_or( kDefaultTextScale );
        mTooltipDelay = table["appearance"]["tooltip_delay"].value_or( kDefaultTooltipDelay );
        mTextScale = glm::clamp( mTextScale, 0.8f, 1.6f );
        mTooltipDelay = glm::clamp( mTooltipDelay, 0.0f, 2.0f );
        mCompact = table["appearance"]["compact"].value_or( kDefaultCompactSpacing );
        mState->mShowStatusDateTime = table["appearance"]["show_status_date_time"].value_or( true );

        // Buttons missing from older preferences take the ToolbarSettings defaults.
        constexpr EditorState::ToolbarSettings kDefaultToolbar{};

        for ( const auto &button: kToolbarButtons ) {
            mState->mToolbarSettings.*( button.mIsShown ) = table["appearance"]["toolbar_buttons"][button.mKey].value_or( kDefaultToolbar.*( button.mIsShown ) );
        }

        mState->mHeaderGradientColor = EditorState::kDefaultHeaderGradientColor;
        // Older preferences store RGB only; keep the original opacity for them.
        if ( const auto *color{ table["appearance"]["header_gradient_color"].as_array() }; color && ( color->size() == 3 || color->size() == 4 ) ) {
            for ( core::usize channel{}; channel < color->size(); ++channel ) {
                const float value{ ( *color )[channel].value_or( EditorState::kDefaultHeaderGradientColor[channel] ) };
                mState->mHeaderGradientColor[channel] = glm::clamp( value, 0.0f, 1.0f );
            }
        }
        // Adopt the current default for preferences that saved the old gold
        // default, while preserving custom colors and the chosen opacity.
        const core::float3 oldDefault{ 232.0f / 255.0f, 202.0f / 255.0f, 118.0f / 255.0f };

        if ( table["version"].value_or( 1 ) < 2 && glm::all( glm::lessThan(
                                                       glm::abs( core::float3{ mState->mHeaderGradientColor } - oldDefault ), core::float3{ 0.5f / 255.0f } ) ) ) {
            const float alpha{ mState->mHeaderGradientColor.a };
            mState->mHeaderGradientColor = EditorState::kDefaultHeaderGradientColor;
            mState->mHeaderGradientColor.a = alpha;
        }
        // Update the previous default tint without replacing custom user colors.
        const core::float4 previousBlue{ 22.0f / 255.0f, 79.0f / 255.0f, 122.0f / 255.0f, 175.0f / 255.0f };

        if ( table["version"].value_or( 1 ) < 3 && glm::all( glm::lessThan(
                                                       glm::abs( mState->mHeaderGradientColor - previousBlue ), core::float4{ 0.5f / 255.0f } ) ) ) {
            mState->mHeaderGradientColor = EditorState::kDefaultHeaderGradientColor;
        }

        const auto language{ table["appearance"]["language"].value_or( std::string{} ) };
        text::LocalizationService::Get()->SetLanguage( language.empty() ? GetStandardLanguage() : text::InferIso( language.c_str() ) );

        mVsync = table["viewport"]["vsync"].value_or( true );
        mGraphicsApi = table["rendering"]["graphics_api"].value_or( std::string{} ).c_str();
        mPerformanceOverlay = table["viewport"]["performance_overlay"].value_or( false );
        mUtilityOverlay = table["viewport"]["utility_overlay"].value_or( true );
        mState->mCenterPivot = table["viewport"]["center_pivot"].value_or( true );
        mState->mTransformChildren = table["viewport"]["transform_children"].value_or( true );

        auto &snap{ mState->mViewSettings.mSnap };
        const TransformSnap defaults{};
        snap.mMove = table["viewport"]["snap_move"].value_or( defaults.mMove );
        snap.mRotate = table["viewport"]["snap_rotate"].value_or( defaults.mRotate );
        snap.mScale = table["viewport"]["snap_scale"].value_or( defaults.mScale );
        snap.mWorldGrid = table["viewport"]["snap_world_grid"].value_or( defaults.mWorldGrid );
        mState->mViewSettings.mSnapsAlways = table["viewport"]["snap_always"].value_or( false );

        using ToolsLayout = EditorState::ViewSettings::ToolsLayout;
        using OrientationAnchor = EditorState::ViewSettings::OrientationAnchor;
        using VertexVisibility = EditorState::ViewSettings::SoftBodyVertexVisibility;

        mState->mViewSettings.mSoftBodyVertexVisibility = static_cast<VertexVisibility>(
            glm::clamp( table["viewport"]["cloth_vertices"].value_or( as<i32>( VertexVisibility::eSelected ) ),
                as<i32>( VertexVisibility::eHidden ), as<i32>( VertexVisibility::eAll ) ) );

        mState->mViewSettings.mToolsLayout = static_cast<ToolsLayout>(
            glm::clamp( table["viewport"]["tools_layout"].value_or( as<i32>( ToolsLayout::eDefault ) ),
                as<i32>( ToolsLayout::eDefault ), as<i32>( ToolsLayout::eClassic ) ) );
        mState->mViewSettings.mOrientationAnchor = static_cast<OrientationAnchor>(
            glm::clamp( table["viewport"]["orientation_anchor"].value_or( as<i32>( OrientationAnchor::eBottomLeft ) ),
                as<i32>( OrientationAnchor::eBottomLeft ), as<i32>( OrientationAnchor::eTopRight ) ) );
        mState->mViewSettings.mClassicOrientationAnchor = static_cast<OrientationAnchor>(
            glm::clamp( table["viewport"]["classic_orientation_anchor"].value_or( as<i32>( OrientationAnchor::eBottomLeft ) ),
                as<i32>( OrientationAnchor::eBottomLeft ), as<i32>( OrientationAnchor::eTopRight ) ) );

        const EditorState::ViewSettings defaultView{};

        for ( const auto &preference: kViewSwitchPreferences ) {
            mState->mViewSettings.*( preference.mValue ) = table["viewport"][preference.mKey].value_or( defaultView.*( preference.mValue ) );
        }

        mState->mViewSettings.mLensPicture = static_cast<LensPicture>( glm::clamp( table["viewport"]["lens_picture"].value_or( as<i32>( defaultView.mLensPicture ) ), 0, as<i32>( LensPicture::eCount ) - 1 ) );
        mState->mViewSettings.mLineWidth = table["viewport"]["line_width"].value_or( defaultView.mLineWidth );
        mState->mViewSettings.mGuides = {
            .mThirds = table["viewport"]["guide_thirds"].value_or( defaultView.mGuides.mThirds ),
            .mSafeArea = table["viewport"]["guide_safe_area"].value_or( defaultView.mGuides.mSafeArea ),
            .mShape = glm::max( table["viewport"]["guide_shape"].value_or( defaultView.mGuides.mShape ), 0.0f ),
        };

        mState->mExternalEditor = filesystem::Path{ table["scripting"]["editor"].value_or( std::string{} ) };
        mState->mOpensScriptWorkspace = table["scripting"]["opens_workspace"].value_or( false );

        using DebuggerSettings = EditorState::DebuggerSettings;
        const auto debugger{ table["debugger"] };
        mState->mDebuggerSettings = {
            .mStopsAtErrors = debugger["stops_at_errors"].value_or( true ),
            .mServesEditors = debugger["serves_editors"].value_or( false ),
            .mPort = static_cast<core::u16>( glm::clamp( debugger["port"].value_or( static_cast<int>( DebuggerSettings::kDefaultPort ) ), kMinMcpPort, kMaxMcpPort ) ),
        };

        using ScriptEditorSettings = EditorState::ScriptEditorSettings;
        constexpr ScriptEditorSettings kDefaultScriptEditor{};
        const auto scriptEditor{ table["script_editor"] };
        mState->mScriptEditorSettings = {
            .mMinimap = scriptEditor["minimap"].value_or( kDefaultScriptEditor.mMinimap ),
            .mWordWrap = scriptEditor["word_wrap"].value_or( kDefaultScriptEditor.mWordWrap ),
            .mWhitespace = scriptEditor["whitespace"].value_or( kDefaultScriptEditor.mWhitespace ),
            .mLineFolding = scriptEditor["line_folding"].value_or( kDefaultScriptEditor.mLineFolding ),
            .mTextScale = glm::clamp( scriptEditor["text_scale"].value_or( kDefaultScriptEditor.mTextScale ), ScriptEditorSettings::kMinimumTextScale, ScriptEditorSettings::kMaximumTextScale ),
            .mPalette = static_cast<imgui::TextEditorPalette>( glm::clamp( scriptEditor["palette"].value_or( 0 ), 0, as<i32>( imgui::TextEditorPalette::eRetroBlue ) ) ),
        };

        ApplyMcpSettings( table["mcp"], mState->mMcpSettings );

        const auto cacheLimit{ table["cache"]["limit_gigabytes"].value_or( static_cast<i32>( EditorState::kDefaultCacheLimitGigabytes ) ) };
        mState->mCacheLimitGigabytes = static_cast<u32>( glm::max( cacheLimit, 0 ) );
        mState->mImportMemoryGigabytes = static_cast<u32>( glm::max( table["cache"]["import_memory_gigabytes"].value_or( 0 ), 0 ) );

        const auto saving{ table["saving"] };
        mState->mAutoSave = {
            .mIsEnabled = saving["automatic"].value_or( EditorState::AutoSaveSettings{}.mIsEnabled ),
            .mMinutes = glm::clamp( saving["minutes"].value_or( EditorState::AutoSaveSettings{}.mMinutes ), EditorState::AutoSaveSettings::kFewestMinutes, EditorState::AutoSaveSettings::kMostMinutes ),
        };
        mState->mShowsNotices = table["appearance"]["show_notices"].value_or( true );

        const auto fileDropAnswer{ table["assets"]["dropped_files"].value_or( 0 ) };
        mState->mFileDropAnswer = static_cast<FileDropAnswer>( glm::clamp( fileDropAnswer, 0, static_cast<i32>( FileDropAnswer::eCount ) - 1 ) );

        for ( u32 system{}; system < project::kExportSystemCount; ++system ) {
            mState->mPlayerFolders[system] = table["players"][project::GetExportSystemName( static_cast<project::ExportSystem>( system ) )].value_or( "" );
        }

        const auto projectApiAnswer{ table["rendering"]["project_api"].value_or( 0 ) };
        mState->mProjectApiAnswer = static_cast<ProjectApiAnswer>( glm::clamp( projectApiAnswer, 0, static_cast<i32>( ProjectApiAnswer::eCount ) - 1 ) );

        const auto textures{ table["textures"] };
        mState->mTextureResidency = {
            .mStreamTextures = textures["stream"].value_or( asset::ResidencySettings{}.mStreamTextures ),
            .mTextureLimitBytes = static_cast<usize>( glm::max( textures["limit_megabytes"].value_or( 0 ), 0 ) ) * kBytesPerMegabyte,
        };
        return true;
    }

    auto PreferencesPanel::CaptureText() const -> eastl::string {
        toml::table toolbarButtons{};

        for ( const auto &button: kToolbarButtons ) {
            toolbarButtons.insert( button.mKey, mState->mToolbarSettings.*( button.mIsShown ) );
        }

        const auto &view{ mState->mViewSettings };
        toml::table viewport{
            { "vsync", mVsync },
            { "performance_overlay", mPerformanceOverlay },
            { "utility_overlay", mUtilityOverlay },
            { "center_pivot", mState->mCenterPivot },
            { "transform_children", mState->mTransformChildren },
            { "cloth_vertices", as<i32>( view.mSoftBodyVertexVisibility ) },
            { "tools_layout", as<i32>( view.mToolsLayout ) },
            { "orientation_anchor", as<i32>( view.mOrientationAnchor ) },
            { "classic_orientation_anchor", as<i32>( view.mClassicOrientationAnchor ) },
            { "snap_move", view.mSnap.mMove },
            { "snap_rotate", view.mSnap.mRotate },
            { "snap_scale", view.mSnap.mScale },
            { "snap_world_grid", view.mSnap.mWorldGrid },
            { "snap_always", view.mSnapsAlways },
            { "line_width", view.mLineWidth },
            { "lens_picture", as<i32>( view.mLensPicture ) },
            { "guide_thirds", view.mGuides.mThirds },
            { "guide_safe_area", view.mGuides.mSafeArea },
            { "guide_shape", view.mGuides.mShape }
        };

        for ( const auto &preference: kViewSwitchPreferences ) {
            viewport.insert( preference.mKey, view.*( preference.mValue ) );
        }

        const auto color{ mState->mHeaderGradientColor };
        const auto &scriptEditor{ mState->mScriptEditorSettings };
        toml::table table{
            { "version", 3 },
            { "appearance", toml::table{
                                { "theme", mTheme.c_str() },
                                { "font_family", mFontChoices[mFontIndex].mFamily.c_str() },
                                { "text_scale", mTextScale },
                                { "console_use_editor_font", mConsoleUseEditorFont },
                                { "console_font_family", mFontChoices[mConsoleFontIndex].mFamily.c_str() },
                                { "console_text_scale", mConsoleTextScale },
                                { "tooltip_delay", mTooltipDelay },
                                { "compact", mCompact },
                                { "show_status_date_time", mState->mShowStatusDateTime },
                                { "show_notices", mState->mShowsNotices },
                                { "header_gradient_color", toml::array{ color.r, color.g, color.b, color.a } },
                                { "toolbar_buttons", std::move( toolbarButtons ) } } },
            { "viewport", std::move( viewport ) },
            { "scripting", toml::table{ { "editor", mState->mExternalEditor.GetC_Str() }, { "opens_workspace", mState->mOpensScriptWorkspace } } },
            { "debugger", toml::table{
                              { "stops_at_errors", mState->mDebuggerSettings.mStopsAtErrors },
                              { "serves_editors", mState->mDebuggerSettings.mServesEditors },
                              { "port", static_cast<int>( mState->mDebuggerSettings.mPort ) } } },
            { "script_editor", toml::table{
                                   { "minimap", scriptEditor.mMinimap },
                                   { "word_wrap", scriptEditor.mWordWrap },
                                   { "whitespace", scriptEditor.mWhitespace },
                                   { "line_folding", scriptEditor.mLineFolding },
                                   { "text_scale", scriptEditor.mTextScale },
                                   { "palette", as<i32>( scriptEditor.mPalette ) } } },
            { "mcp", CaptureMcpSettings( mState->mMcpSettings ) },
            { "cache", toml::table{ { "limit_gigabytes", static_cast<i32>( mState->mCacheLimitGigabytes ) },
                                    { "import_memory_gigabytes", static_cast<i32>( mState->mImportMemoryGigabytes ) } } },
            { "saving", toml::table{ { "automatic", mState->mAutoSave.mIsEnabled }, { "minutes", mState->mAutoSave.mMinutes } } },
            { "assets", toml::table{ { "dropped_files", static_cast<i32>( mState->mFileDropAnswer ) } } },
            { "rendering", toml::table{ { "project_api", static_cast<i32>( mState->mProjectApiAnswer ) } } },
            { "textures", toml::table{
                              { "stream", mState->mTextureResidency.mStreamTextures },
                              { "limit_megabytes", static_cast<i32>( mState->mTextureResidency.mTextureLimitBytes / kBytesPerMegabyte ) } } }
        };

        // Only what differs from app-config.toml, whose values count otherwise.
        if ( const auto language{ text::LocalizationService::Get()->GetCurrentLanguage() }; language != GetStandardLanguage() ) {
            table["appearance"].as_table()->insert( "language", std::string_view{ GetLocale( language ) } );
        }

        for ( u32 system{}; system < project::kExportSystemCount; ++system ) {
            if ( const auto &folder{ mState->mPlayerFolders[system] }; !folder.IsEmpty() ) {
                auto *players{ table.insert( "players", toml::table{} ).first->second.as_table() };
                players->insert( project::GetExportSystemName( static_cast<project::ExportSystem>( system ) ), folder.GetC_Str() );
            }
        }

        if ( !mGraphicsApi.empty() ) {
            table["rendering"].as_table()->insert( "graphics_api", mGraphicsApi.c_str() );
        }

        std::ostringstream contents;
        contents << table;
        return eastl::string{ contents.str().c_str() };
    }

    auto PreferencesPanel::SaveChanges() -> void {
        auto text{ CaptureText() };

        if ( text == mSavedText ) {
            return;
        }

        // A file that can't be written is tried again at the next change.
        mSavedText = eastl::move( text );

        try {
            filesystem::FileHandle file{ filesystem::FileService::Get()->CreateNewFile( mPath ) };

            if ( file.IsEmpty() ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot open preferences file for writing." );
            }

            file->Write( mSavedText.c_str() );
            mState->mUndo.MarkSaved( { .mKind = UndoDocumentKind::ePreferences } );
            mProblem.clear();
        } catch ( const std::exception &error ) {
            mProblem = error.what();
        }
    }

}// namespace mikoto::editor
