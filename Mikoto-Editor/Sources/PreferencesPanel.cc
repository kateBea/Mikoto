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

#include <filesystem>

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Text/LocalizationService.hh>

#include <Application/StartupPreferences.hh>
#include <Application/EditorPaths.hh>
#include <Application/PageList.hh>
#include <Application/SettingsForm.hh>
#include <Application/SettingsUndo.hh>

#include <Panels/PreferencesPanel.hh>
#include <Panels/ViewportPanel.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kListWidth{ 15.0f };
    static constexpr f32 kNarrowestWidth{ 44.0f }; /**< below it the list becomes a menu */
    static constexpr f32 kPagePadding{ 1.4f };
    static constexpr f32 kStripPadding{ 0.6f };

    // In pixels, between the strips and the page.
    static constexpr f32 kLine{ 1.0f };

    // Changes are looked for this often.
    static constexpr f64 kSaveSeconds{ 0.5 };

    const eastl::array<PreferencesPanel::Page, static_cast<usize>( PreferencesPanel::PageName::eCount )> PreferencesPanel::kPages{ {
        {
            .mName = "preferences_appearance",
            .mAbout = "preferences_appearance_about",
            .mIcon = ICON_MD_PALETTE,
            .mDraw = &PreferencesPanel::DrawAppearance,
        },
        {
            .mName = "preferences_toolbars",
            .mAbout = "preferences_toolbars_about",
            .mIcon = ICON_MD_VIEW_DAY,
            .mDraw = &PreferencesPanel::DrawToolbars,
        },
        {
            .mName = "preferences_viewport",
            .mAbout = "preferences_viewport_about",
            .mIcon = ICON_MD_CROP_ORIGINAL,
            .mDraw = &PreferencesPanel::DrawViewport,
        },
        {
            .mName = "preferences_rendering",
            .mAbout = "preferences_rendering_about",
            .mIcon = ICON_MD_MEMORY,
            .mDraw = &PreferencesPanel::DrawRendering,
        },
        {
            .mName = "preferences_shortcuts",
            .mAbout = "preferences_shortcuts_help",
            .mIcon = ICON_MD_KEYBOARD,
            .mDraw = &PreferencesPanel::DrawShortcuts,
        },
        {
            .mName = "preferences_script_editor_page",
            .mAbout = "preferences_script_editor_about",
            .mIcon = ICON_MD_CODE,
            .mDraw = &PreferencesPanel::DrawScriptEditor,
        },
        {
            .mName = "preferences_assistant",
            .mAbout = "preferences_assistant_about",
            .mIcon = ICON_MD_AUTO_AWESOME,
            .mDraw = &PreferencesPanel::DrawAssistant,
        },
        {
            .mName = "preferences_storage",
            .mAbout = "cache_help",
            .mIcon = ICON_MD_STORAGE,
            .mDraw = &PreferencesPanel::DrawStorage,
        },
        {
            .mName = "editor_layer_renderer",
            .mAbout = "preferences_renderer_about",
            .mIcon = ICON_MD_TUNE,
            .mIsProject = true,
            .mDraw = &PreferencesPanel::DrawRenderer,
        },
        {
            .mName = "cache_textures",
            .mAbout = "preferences_textures_about",
            .mIcon = ICON_MD_IMAGE,
            .mIsProject = true,
            .mDraw = &PreferencesPanel::DrawTextures,
        },
        {
            .mName = "preferences_project_physics",
            .mAbout = "preferences_physics_about",
            .mIcon = ICON_MD_SPORTS_SOCCER,
            .mIsProject = true,
            .mDraw = &PreferencesPanel::DrawPhysics,
        },
        {
            .mName = "preferences_project_input",
            .mAbout = "preferences_input_help",
            .mIcon = ICON_MD_VIDEOGAME_ASSET,
            .mIsProject = true,
            .mDraw = &PreferencesPanel::DrawInput,
        },
        {
            .mName = "preferences_tags_and_layers",
            .mAbout = "preferences_tags_and_layers_help",
            .mIcon = ICON_MD_LAYERS,
            .mIsProject = true,
            .mDraw = &PreferencesPanel::DrawTagsAndLayers,
        },
        {
            .mName = "preferences_scripts",
            .mAbout = "preferences_scripts_about",
            .mIcon = ICON_MD_FORMAT_LIST_NUMBERED,
            .mIsProject = true,
            .mDraw = &PreferencesPanel::DrawScripts,
        },
        {
            .mName = "platform_title",
            .mAbout = "platform_placeholder_help",
            .mIcon = ICON_MD_DEVICES,
            .mIsProject = true,
            .mDraw = &PreferencesPanel::DrawPlatform,
        },
    } };

    MKT_NODISCARD static auto GetBundledFonts() -> eastl::vector<platform::InstalledFontFamily> {
        const auto &fonts{ GetEditorPaths().mFonts };

        // The first family is the editor's default.
        return {
            { .mFamily = "Inter", .mPath = "Resources/Fonts/Inter/static/Inter-Regular.ttf" },
            { .mFamily = "Rajdhani", .mPath = filesystem::Path{ fonts / "Rajdhani/Rajdhani-Regular.ttf" } },
            { .mFamily = "Fira Sans" },
            { .mFamily = "Lexend", .mPath = filesystem::Path{ fonts / "Lexend/static/Lexend-Regular.ttf" } },
            { .mFamily = "JetBrains Mono", .mPath = "Resources/Fonts/JetBrains_Mono/static/JetBrainsMono-Regular.ttf" },
            { .mFamily = "Noto Sans JP", .mPath = "Resources/Fonts/Noto_Sans_JP/static/NotoSansJP-Regular.ttf" }
        };
    }

    PreferencesPanel::PreferencesPanel( const PreferencesPanelCreateInfo &info )
        : Panel{ "Preferences", "Preferences", info.mGroup, info.mIsToggleable },
          mState{ info.mState },
          mMcp{ info.mMcp },
          mViewportPanel{ info.mViewportPanel },
          mCameraPanel{ info.mCameraPanel },
          mActionManager{ info.mActions },
          mOpenRenderer{ info.mOpenRenderer },
          mOriginalStyle{ ImGui::GetStyle() },
          mFontChoices{ GetBundledFonts() },
          mBundledFontCount{ mFontChoices.size() } {
        mPath = filesystem::Path{ GetPreferencesPath() };
        mThemes = eastl::make_unique<ThemeEditor>( filesystem::Path{ GetUserDirectory() / "Editor" / "Themes" } );
        mConsoleFontIndex = GetDefaultConsoleFontIndex();
        mPanelIsVisible = false;
        Load();
        mSavedText = CaptureText();
    }

    auto PreferencesPanel::OpenPlatformSettings() -> void {
        mPage = PageName::ePlatform;
        mSearch.Clear();
        SetVisible( true );
    }

    auto PreferencesPanel::ApplyPending() -> void {
        if ( !mIsPending ) {
            return;
        }

        // Before any panel pushes style variables: never replace the style in the middle of a window, nor multiply its
        // spacing every frame.
        auto &style{ ImGui::GetStyle() };
        style = mOriginalStyle;

        const auto &theme{ mThemes->Resolve( mTheme ) };
        theme.ApplyTo( style );
        imgui::SetActiveThemeColors( theme );
        style.FontScaleMain = mTextScale;
        style.HoverDelayNormal = mTooltipDelay;

        if ( mCompact ) {
            style.FramePadding.y = 2.0f;
            style.ItemSpacing.y = 4.0f;
        }

        auto *service{ imgui::ImGuiService::GetPtr() };

        if ( mFontIndex != mAppliedFontIndex ) {
            const auto &font{ mFontChoices[mFontIndex] };
            service->QueueInterfaceFont( font.mPath, font.mFaceIndex );
            mAppliedFontIndex = mFontIndex;
        }

        const auto consoleIndex{ mConsoleUseEditorFont ? mFontIndex : mConsoleFontIndex };

        if ( mAppliedConsoleFontIndex != consoleIndex ) {
            const auto &font{ mFontChoices[consoleIndex] };
            service->QueueConsoleFont( font.mPath, font.mFaceIndex );
            mAppliedConsoleFontIndex = consoleIndex;
        }

        service->SetConsoleFontScale( mConsoleTextScale );
        renderer::RenderSystem::Get()->GetContext()->SetPresentMode( mVsync ? renderer::rhi::PresentMode::eVSync : renderer::rhi::PresentMode::eLowLatency );
        mViewportPanel->SetEnablePerformanceOverlay( mPerformanceOverlay );
        mViewportPanel->SetEnableUtilityOverlay( mUtilityOverlay );
        mIsPending = false;
    }

    auto PreferencesPanel::OnRender( float ) -> void {
        MKT_BEGIN_PROFILER();

        // A window of its own, open even while the preferences are closed.
        mIsPending |= mThemes->DrawWindow( mTheme );

        // Once nothing is held, so that a slider is written once.
        if ( const auto now{ ImGui::GetTime() }; now >= mNextSave && !ImGui::IsAnyItemActive() ) {
            mNextSave = now + kSaveSeconds;
            SaveChanges();
        }

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( { 1000.0f, 700.0f }, ImGuiCond_FirstUseEver );

        // The strips reach the window's edges, and each part has its own padding.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) };
        ImGui::PopStyleVar();

        if ( isOpen ) {
            const auto capture{ [this]() -> eastl::optional<eastl::string> { return CaptureText(); } };
            const auto captureProject{ [this]() -> eastl::optional<eastl::string> { return CaptureProjectSettings( *mState ); } };
            mUndoGesture.Begin( mState->mUndo, capture );
            mProjectUndoGesture.Begin( mState->mUndo, captureProject );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() );

            if ( IsWide() ) {
                DrawPageList();
                ImGui::SameLine( 0.0f, kLine );
            }

            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2{} );
            ImGui::BeginGroup();
            ImGui::PopStyleVar();

            if ( !IsWide() ) {
                DrawTopStrip();
            }

            DrawPage();
            DrawFooter();
            ImGui::EndGroup();
            ImGui::PopStyleVar();

            mUndoGesture.End( mState->mUndo, capture, [this]( eastl::string before, eastl::string after ) {
                const auto memory{ before.size() + after.size() };

                mState->mUndo.Push( *mState, MKT_LOC( "undo_edit_preferences" ),
                    eastl::make_unique<UndoSnapshotCommand<eastl::string>>( UndoDocument{ .mKind = UndoDocumentKind::ePreferences },
                        eastl::move( before ), eastl::move( after ),
                        [this]( EditorState &, const eastl::string &text ) {
                            ( void )ApplyText( text );
                            mIsPending = true;
                            mPanelIsVisible = true;
                        },
                        memory ) );
            } );
            mProjectUndoGesture.End( mState->mUndo, captureProject, [this]( eastl::string before, eastl::string after ) {
                RecordProjectSettings( *mState, eastl::move( before ), eastl::move( after ) );
            } );
        }

        ImGui::End();
    }

    // =================================================
    // The list

    auto PreferencesPanel::IsWide() const -> bool {
        return ImGui::GetWindowWidth() >= ImGui::GetFontSize() * kNarrowestWidth;
    }

    auto PreferencesPanel::DrawPageList() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto padding{ fontSize * kStripPadding };

        if ( imgui::widget::BeginStrip( "Pages", { fontSize * kListWidth, 0.0f }, { 0.0f, padding } ) ) {
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + padding );
            imgui::widget::SearchFilter( "##Search", mSearch, MKT_LOC( "renderer_search" ), ImGui::GetContentRegionAvail().x - padding );
            ImGui::Spacing();

            for ( usize index{}; index < kPages.size(); ++index ) {
                const auto &page{ kPages[index] };

                if ( index == 0 || page.mIsProject != kPages[index - 1].mIsProject ) {
                    DrawPageListGroup( page.mIsProject ? "preferences_group_project" : "preferences_group_editor" );
                }

                const PageListEntry entry{
                    .mNameKey = page.mName,
                    .mIcon = page.mIcon,
                    .mIsMarked = HasCustomValues( page ),
                };

                if ( DrawPageListEntry( entry, !mSearch.IsActive() && static_cast<usize>( mPage ) == index ) ) {
                    mPage = static_cast<PageName>( index );
                    mSearch.Clear();
                }
            }
        }

        ImGui::EndChild();
        const auto minimum{ ImGui::GetItemRectMin() };
        const auto maximum{ ImGui::GetItemRectMax() };
        ImGui::GetWindowDrawList()->AddRectFilled( { maximum.x, minimum.y }, { maximum.x + kLine, maximum.y }, ImGui::GetColorU32( ImGuiCol_Border ) );
    }

    // In a narrow window the search and a menu take the list's place.
    auto PreferencesPanel::DrawTopStrip() -> void {
        const auto padding{ ImGui::GetFontSize() * kStripPadding };

        if ( imgui::widget::BeginStrip( "Top", {}, { padding, padding }, ImGuiChildFlags_AutoResizeY ) ) {
            imgui::widget::SearchFilter( "##Search", mSearch, MKT_LOC( "renderer_search" ), -1.0f );
            DrawPageChoice();
        }

        ImGui::EndChild();
    }

    auto PreferencesPanel::DrawPageChoice() -> void {
        ImGui::SetNextItemWidth( -1.0f );

        if ( !imgui::widget::BeginDropdown( "##Pages", MKT_LOC( kPages[static_cast<usize>( mPage )].mName ).c_str(), ImGuiComboFlags_HeightLargest ) ) {
            return;
        }

        for ( usize index{}; index < kPages.size(); ++index ) {
            if ( ImGui::Selectable( MKT_LOC( kPages[index].mName ).c_str(), static_cast<usize>( mPage ) == index ) ) {
                mPage = static_cast<PageName>( index );
                mSearch.Clear();
            }
        }

        ImGui::EndCombo();
    }

    // =================================================
    // The page

    auto PreferencesPanel::HasCustomValues( const Page &page ) -> bool {
        SettingsForm form{ SettingsFormMode::eProbe };
        form.BeginPage( page.mName );
        ( this->*page.mDraw )( form );
        return form.HasCustomValues();
    }

    auto PreferencesPanel::ResetPage( const Page &page ) -> void {
        SettingsForm form{ SettingsFormMode::eReset };
        form.BeginPage( page.mName );
        ( this->*page.mDraw )( form );
        mIsPending = true;
    }

    auto PreferencesPanel::DrawPage() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto footerHeight{ ImGui::GetFrameHeight() + fontSize * kStripPadding * 2.0f + kLine };
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{ fontSize * kPagePadding, fontSize * kPagePadding } );
        const bool isVisible{ ImGui::BeginChild( "Page", { 0.0f, ImGui::GetContentRegionAvail().y - footerHeight }, ImGuiChildFlags_AlwaysUseWindowPadding ) };
        ImGui::PopStyleVar();

        if ( isVisible ) {
            const auto &page{ kPages[static_cast<usize>( mPage )] };
            SettingsForm form{ &mSearch };

            if ( form.IsSearching() ) {
                for ( const auto &candidate: kPages ) {
                    form.BeginPage( candidate.mName );
                    ( this->*candidate.mDraw )( form );
                }

                if ( !form.HasRows() ) {
                    ImGui::TextDisabled( "%s", MKT_LOC( "renderer_search_nothing" ).c_str() );
                }
            }
            else {
                const auto &reset{ MKT_LOC( "preferences_reset_page" ) };
                const auto resetWidth{ ImGui::CalcTextSize( reset.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
                const auto start{ ImGui::GetCursorPos() };
                const auto right{ start.x + ImGui::GetContentRegionAvail().x };
                DrawPageTitle( page.mName, page.mAbout, resetWidth + fontSize );

                if ( HasCustomValues( page ) ) {
                    const auto next{ ImGui::GetCursorPos() };
                    ImGui::SetCursorPos( { right - resetWidth, start.y } );

                    if ( ImGui::Button( reset.c_str() ) ) {
                        ResetPage( page );
                    }

                    ImGui::SetCursorPos( next );
                }

                if ( page.mIsProject && !mState->mHasProject ) {
                    ImGui::TextDisabled( "%s", MKT_LOC( "preferences_project_required" ).c_str() );
                }

                form.BeginPage( page.mName );
                ( this->*page.mDraw )( form );
            }

            mIsPending |= form.HasChanged();
        }

        ImGui::EndChild();
    }

    // =================================================
    // The footer

    // The last step, if it was one of this window's.
    auto PreferencesPanel::CanUndo() const -> bool {
        const auto &history{ mState->mUndo };

        if ( !history.CanUndo() ) {
            return false;
        }

        const auto &step{ history.GetSteps()[history.GetIndex() - 1] };
        return step.Touches( { .mKind = UndoDocumentKind::ePreferences } ) || step.Touches( { .mKind = UndoDocumentKind::eProjectSettings } );
    }

    auto PreferencesPanel::DrawFooter() -> void {
        const auto minimum{ ImGui::GetItemRectMin() };
        const auto maximum{ ImGui::GetItemRectMax() };
        ImGui::GetWindowDrawList()->AddRectFilled( { minimum.x, maximum.y }, { maximum.x, maximum.y + kLine }, ImGui::GetColorU32( ImGuiCol_Border ) );
        ImGui::SetCursorScreenPos( { minimum.x, maximum.y + kLine } );
        const auto fontSize{ ImGui::GetFontSize() };

        if ( imgui::widget::BeginStrip( "Footer", {}, { fontSize * kPagePadding, fontSize * kStripPadding } ) ) {
            const auto &style{ ImGui::GetStyle() };
            const auto getWidth{ [&]( const eastl::string &name ) { return ImGui::CalcTextSize( name.c_str() ).x + style.FramePadding.x * 2.0f; } };
            const auto &undo{ MKT_LOC( "shortcut_undo" ) };
            const auto &reset{ MKT_LOC( "preferences_reset_defaults" ) };
            const auto buttonsWidth{ getWidth( undo ) + style.ItemSpacing.x + getWidth( reset ) };
            const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };

            // Only when they couldn't be saved is there something to say.
            if ( !mProblem.empty() ) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eError ), "%s", ICON_MD_WARNING );
                ImGui::SameLine();

                // Cut where the buttons start.
                const auto textStart{ ImGui::GetCursorScreenPos() };
                const auto textEnd{ textStart.x + end - buttonsWidth - style.ItemSpacing.x - ImGui::GetCursorPosX() };
                ImGui::PushClipRect( textStart, { textEnd, textStart.y + ImGui::GetFrameHeight() }, true );
                ImGui::TextUnformatted( mProblem.c_str() );
                ImGui::PopClipRect();
                imgui::widget::TooltipText( mProblem );
                ImGui::SameLine();
            }

            ImGui::SetCursorPosX( end - buttonsWidth );
            ImGui::BeginDisabled( !CanUndo() );

            if ( ImGui::Button( undo.c_str() ) ) {
                mState->mUndo.RequestUndo();
            }

            ImGui::EndDisabled();
            ImGui::SameLine();

            if ( ImGui::Button( reset.c_str() ) ) {
                ResetAll();
            }

            imgui::widget::TooltipText( MKT_LOC( "preferences_reset_defaults_help" ) );
        }

        ImGui::EndChild();
    }

    // Also what no page shows. The project's settings stay.
    auto PreferencesPanel::ResetAll() -> void {
        mTheme = kDefaultTheme;
        mFontIndex = 0;
        mTextScale = kDefaultTextScale;
        mConsoleFontIndex = GetDefaultConsoleFontIndex();
        mConsoleTextScale = kDefaultConsoleTextScale;
        mConsoleUseEditorFont = kDefaultConsoleUseEditorFont;
        mTooltipDelay = kDefaultTooltipDelay;
        mCompact = kDefaultCompactSpacing;
        text::LocalizationService::Get()->SetLanguage( GetStandardLanguage() );
        mVsync = true;
        mGraphicsApi.clear();
        mPerformanceOverlay = false;
        mUtilityOverlay = true;

        mState->mShowStatusDateTime = true;
        mState->mToolbarSettings = {};
        mState->mHeaderGradientColor = EditorState::kDefaultHeaderGradientColor;
        mState->mViewSettings = {};
        mState->mCenterPivot = true;
        mState->mTransformChildren = true;
        mState->mTransformEditRejected = false;
        mState->mExternalEditor = filesystem::Path{};
        mState->mOpensScriptWorkspace = false;
        mState->mDebuggerSettings = {};
        mState->mMcpSettings = {};
        mState->mCacheLimitGigabytes = EditorState::kDefaultCacheLimitGigabytes;
        mState->mImportMemoryGigabytes = 0;
        mState->mFileDropAnswer = FileDropAnswer::eAsk;
        mState->mProjectApiAnswer = ProjectApiAnswer::eAsk;
        mState->mAutoSave = {};
        mState->mShowsNotices = true;
        mState->mTextureResidency = {};
        mIsPending = true;
    }

}// namespace mikoto::editor
