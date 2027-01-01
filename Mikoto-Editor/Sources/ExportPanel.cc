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
#include <EASTL/array.h>

#include <imgui.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Diagnostics/MemoryOwners.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Platform/Program.hh>

#include <Text/LocalizationService.hh>
#include <Threading/TaskService.hh>

#include <Application/BackgroundTasks.hh>
#include <Application/EditorState.hh>
#include <Application/PhoneRunner.hh>
#include <Application/PreviewImage.hh>

#include <Panels/ExportPanel.hh>

#include <Theme/PopupStyle.hh>

namespace mikoto::editor {

    namespace fs = std::filesystem;
    using namespace mikoto::core;
    using project::ExportIssueKind;
    using project::ExportKind;
    using project::ExportStep;
    using project::ExportSystem;

    static constexpr cstr kReleasesUrl{ "https://github.com/kateBea/Mikoto/releases" };
    static constexpr cstr kIconPatterns{ "png,jpg,jpeg,tga,bmp" };
    static constexpr cstr kKeyPatterns{ "jks,keystore,p12,pfx" };

    // In font sizes.
    static constexpr f32 kWindowWidth{ 69.0f };
    static constexpr f32 kWindowHeight{ 43.0f };
    static constexpr f32 kSmallestWidth{ 52.0f };
    static constexpr f32 kSmallestHeight{ 30.0f };
    static constexpr f32 kNotesWidth{ 24.6f };
    static constexpr f32 kPadding{ 1.3f };
    static constexpr f32 kWidePadding{ 2.6f };
    static constexpr f32 kIconSize{ 7.0f };
    static constexpr f32 kIconRounding{ 0.45f };
    static constexpr f32 kNameWidth{ 7.5f };
    static constexpr f32 kWideNameWidth{ 11.5f };
    static constexpr f32 kChoiceWidth{ 15.0f };
    static constexpr f32 kSystemWidth{ 8.5f };
    static constexpr f32 kButtonWidth{ 9.0f };
    static constexpr f32 kStepNameWidth{ 18.0f };
    static constexpr f32 kBarHeight{ 0.45f };
    static constexpr f32 kTitleScale{ 1.4f };

    // A project that was saved takes a moment until the editor says that it's busy.
    static constexpr u32 kFramesUntilSaving{ 3 };

    static constexpr eastl::array<cstr, static_cast<usize>( ExportKind::eCount )> kKindKeys{ "export_kind_game", "export_kind_server", "export_kind_host" };
    static constexpr eastl::array<cstr, 3> kQualityKeys{ "export_quality_fast", "export_quality_balanced", "export_quality_best" };
    static constexpr eastl::array<cstr, project::kExportStepCount> kStepKeys{ "export_step_scripts", "export_step_scenes", "export_step_textures", "export_step_shaders", "export_step_windows", "export_step_linux", "export_step_android" };
    static constexpr eastl::array<cstr, static_cast<usize>( project::ExportOrientation::eCount )> kOrientationKeys{ "export_held_landscape", "export_held_portrait", "export_held_both" };

    template<typename... Args>
    static auto FormatText( const cstr key, const Args &...arguments ) -> eastl::string {
        return string::Format( fmt::runtime( MKT_LOC( key ).c_str() ), arguments... );
    }

    static auto ToFilesystem( const filesystem::Path &path ) -> fs::path {
        return path.GetPathTyped<fs::path>();
    }

    static auto GetFileName( const filesystem::Path &path ) -> eastl::string {
        return eastl::string{ filesystem::Path{ ToFilesystem( path ).filename() }.GetPath() };
    }

    // "Forest" for Forest.mktscn and Forest.mktscn.zst.
    static auto GetSceneName( const filesystem::Path &scene ) -> eastl::string {
        const auto name{ GetFileName( scene ) };
        return name.substr( 0, name.find( '.' ) );
    }

    static auto DrawQuiet( const eastl::string &text, const bool isWrapped = false ) -> void {
        const imgui::ImGuiScopedColor color{ ImGuiCol_Text, imgui::widget::GetQuietTextColor() };

        if ( isWrapped ) {
            ImGui::TextWrapped( "%s", text.c_str() );
        }
        else {
            imgui::widget::FittedText( text.c_str() );
        }
    }

    static auto DrawTitle( const eastl::string &text ) -> void {
        ImGui::PushFont( nullptr, ImGui::GetFontSize() * kTitleScale );
        imgui::widget::FittedText( text.c_str() );
        ImGui::PopFont();
    }

    static auto DrawLine() -> void {
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
    }

    // A place in the same row, also inside a group.
    static auto GoTo( const float place ) -> void {
        ImGui::SameLine();
        ImGui::SetCursorPosX( place );
    }

    // The name on the left, and what follows starts at the same place in every row.
    static auto StartRow( const cstr key, const f32 nameWidth ) -> void {
        const auto start{ ImGui::GetCursorPosX() };
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( MKT_LOC( key ).c_str() );
        GoTo( start + ImGui::GetFontSize() * nameWidth );
    }

    static auto DrawLink( const eastl::string &text ) -> bool {
        const imgui::ImGuiScopedColor color{ ImGuiCol_TextLink, imgui::GetColor( imgui::ThemeColor::eAccent ) };
        return ImGui::TextLink( text.c_str() );
    }

    static auto ResizeText( ImGuiInputTextCallbackData *data ) -> int {
        auto &value{ *static_cast<eastl::string *>( data->UserData ) };
        value.resize( static_cast<usize>( data->BufTextLen ) );
        data->Buf = value.data();
        return 0;
    }

    static auto DrawTextField( const cstr id, const cstr hint, eastl::string &value ) -> bool {
        return ImGui::InputTextWithHint( id, hint, value.data(), value.capacity() + 1, ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_AutoSelectAll, ResizeText, &value );
    }

    // One of a few, as an index.
    template<usize Count>
    static auto DrawChoice( const cstr id, const eastl::array<cstr, Count> &keys, usize &chosen ) -> bool {
        bool isChanged{};

        if ( imgui::widget::BeginDropdown( id, MKT_LOC( keys[chosen] ).c_str() ) ) {
            for ( usize index{}; index < keys.size(); ++index ) {
                if ( ImGui::Selectable( MKT_LOC( keys[index] ).c_str(), index == chosen ) ) {
                    chosen = index;
                    isChanged = true;
                }
            }

            ImGui::EndCombo();
        }

        return isChanged;
    }

    ExportPanel::ExportPanel( const ExportPanelCreateInfo &info )
        : Panel{ "Export", "Export", info.mGroup, info.mIsToggleable },
          mState{ info.mState },
          mTasks{ info.mTasks },
          mDevice{ info.mDevice },
          mGetProject{ info.mGetProject },
          mIsBusy{ info.mIsBusy },
          mSaveProject{ info.mSaveProject },
          mShowCompiler{ info.mShowCompiler } {
        SetVisible( false );
    }

    auto ExportPanel::Open() -> void {
        Focus();
        mIsSearchWanted = true;
        mPhoneTool = FindPhoneTool();

        if ( mStage == Stage::eFinished ) {
            mStage = Stage::eChoosing;
        }
    }

    // ---------------------------------------------------------------- What a worker finds

    auto ExportPanel::StartSearch() -> void {
        mIsSearchWanted = false;
        mSearch = eastl::make_shared<Search>();

        threading::TaskService::Get()->ExecuteWorkerTask( [search = mSearch, input = project::ExportCheckInput::Make( *mProject ), folders = mState->mPlayerFolders] {
            ExportFindings findings{};

            try {
                findings = FindExportIssues( input, folders );
            } catch ( const std::exception &error ) {
                // The files were changed while it looked.
                findings.mReport.mIssues.push_back( { .mKind = ExportIssueKind::eUnreadableFile, .mFile = input.mProject, .mDetail = error.what() } );
            }

            const std::lock_guard lock{ search->mMutex };
            search->mFindings = eastl::move( findings );
            search->mIsReady = true;
        } );
    }

    auto ExportPanel::TakeSearch() -> void {
        if ( !mSearch ) {
            return;
        }

        {
            const std::lock_guard lock{ mSearch->mMutex };

            if ( !mSearch->mIsReady ) {
                return;
            }

            mFindings = eastl::move( mSearch->mFindings );
        }

        mSearch.reset();
        mHasFindings = true;
    }

    auto ExportPanel::GetPlayer( const ExportSystem system ) const -> const project::ExportPlayer & {
        return mFindings.mPlayers[static_cast<usize>( system )];
    }

    // ---------------------------------------------------------------- From one part to the next

    auto ExportPanel::Apply() -> void {
        mProject->SetExportSettings( mSettings );
    }

    auto ExportPanel::GetObstacle() const -> cstr {
        if ( mState->mRuntimeActive ) {
            return "export_stop_playing";
        }

        if ( !mHasFindings || mSearch ) {
            return "export_looking";
        }

        bool hasSystem{};
        bool isPlayerMissing{ !GetPlayer( project::GetHostSystem() ).IsValid() };

        for ( u32 index{}; index < project::kExportSystemCount; ++index ) {
            if ( const auto system{ static_cast<ExportSystem>( index ) }; mSettings.IsFor( system ) ) {
                hasSystem = true;
                isPlayerMissing |= !GetPlayer( system ).IsValid();
            }
        }

        if ( !hasSystem ) {
            return "export_no_system";
        }

        if ( mSettings.IsFor( ExportSystem::eAndroid ) && !mSettings.mAndroidId.empty() && !project::IsAndroidId( mSettings.mAndroidId ) ) {
            return "export_phone_bad_id";
        }

        if ( mSettings.IsFor( ExportSystem::eAndroid ) && !mSettings.mAndroidKey.IsEmpty() && mKeyPassword.empty() ) {
            return "export_phone_needs_password";
        }

        return isPlayerMissing || mFindings.mReport.HasErrors() ? "export_problems_first" : "";
    }

    auto ExportPanel::StartRunning() -> void {
        mSystems.clear();

        for ( u32 index{}; index < project::kExportSystemCount; ++index ) {
            if ( const auto system{ static_cast<ExportSystem>( index ) }; mSettings.IsFor( system ) ) {
                mSystems.push_back( system );
            }
        }

        mJob = StartExport( *mTasks, {
            .mProject = mProject->GetLocation(),
            .mTitle = FormatText( "export_task", project::GetExportName( *mProject ).c_str() ),
            .mPlayer = GetPlayer( project::GetHostSystem() ),
            .mSystems = mSystems,
            .mPlayerFolders = mState->mPlayerFolders,
            .mKeyPassword = mSettings.IsFor( ExportSystem::eAndroid ) && !mSettings.mAndroidKey.IsEmpty() ? mKeyPassword : eastl::string{},
        } );
        mStage = mJob ? Stage::eRunning : Stage::eChoosing;
    }

    auto ExportPanel::UpdateStage() -> void {
        if ( mStage == Stage::eSaving ) {
            // The player reads the project's files, so they have to be there first.
            if ( ++mSavingFrames < kFramesUntilSaving || mIsBusy() ) {
                return;
            }

            if ( mState->mHasUnsavedChanges ) {
                mStage = Stage::eChoosing; // it couldn't be saved, or a question was answered with no
                return;
            }

            StartRunning();
        }

        if ( mStage == Stage::eRunning && mJob->GetState().mIsFinished ) {
            mStage = mJob->GetState().mIsStopped ? Stage::eChoosing : Stage::eFinished;
        }
    }

    // ---------------------------------------------------------------- What the game is

    auto ExportPanel::DrawIcon( const float size ) -> void {
        if ( mIconFile != mSettings.mIcon ) {
            mIconFile = mSettings.mIcon;
            mIcon = mIconFile.IsEmpty() ? renderer::rhi::TextureHandle{} : LoadPreviewTexture( mDevice, mIconFile, "Icon of the game" );
        }

        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 maximum{ minimum.x + size, minimum.y + size };
        const auto rounding{ ImGui::GetFontSize() * kIconRounding };
        const bool isClicked{ ImGui::InvisibleButton( "##Icon", { size, size }, ImGuiButtonFlags_EnableNav ) };
        const bool isHovered{ ImGui::IsItemHovered() };
        imgui::SetCursorHandOnLastItemHovered();

        auto picked{ isClicked ? filesystem::OpenFileDialog( { { MKT_LOC( "export_icon" ).c_str(), kIconPatterns } } ) : filesystem::Path{} };

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                picked = filesystem::Path{ static_cast<cstr>( payload->Data ) };
            }

            ImGui::EndDragDropTarget();
        }

        imgui::widget::TooltipText( MKT_LOC( mSettings.mIcon.IsEmpty() ? "export_icon_help" : "export_icon_change" ) );

        if ( ImGui::BeginPopupContextItem( "##IconMenu" ) ) {
            if ( ImGui::MenuItem( MKT_LOC( "export_icon_remove" ).c_str(), nullptr, false, !mSettings.mIcon.IsEmpty() ) ) {
                mSettings.mIcon = {};
            }

            ImGui::EndPopup();
        }

        if ( !picked.IsEmpty() ) {
            mSettings.mIcon = picked.ToAbsolute();
        }

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( isHovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg ), rounding );

        if ( mIcon ) {
            DrawPreviewImage( draw, minimum, maximum, mIcon, rounding );
        }
        else {
            imgui::widget::DrawCenteredIcon( ICON_MD_ADD_PHOTO_ALTERNATE, minimum, maximum );
        }
    }

    static auto GetPlayerHelp( const ExportSystem system ) -> eastl::string {
        return system == ExportSystem::eAndroid ? eastl::string{ MKT_LOC( "export_phone_player_help" ) } : FormatText( "export_player_help", project::GetExportSystemTitle( system ) );
    }

    auto ExportPanel::DrawFirstScene() -> void {
        const auto chosen{ mSettings.mFirstScene.IsEmpty() ? mProject->GetScenePath() : mSettings.mFirstScene };

        if ( !imgui::widget::BeginDropdown( "##FirstScene", chosen.IsEmpty() ? MKT_LOC( "export_no_scene" ).c_str() : GetSceneName( chosen ).c_str() ) ) {
            imgui::widget::TooltipText( chosen.IsEmpty() ? eastl::string{} : GetShownPath( chosen ) );
            return;
        }

        for ( const auto &scene: mFindings.mReport.mScenes ) {
            ImGui::PushID( scene.GetC_Str() );

            if ( ImGui::Selectable( GetSceneName( scene ).c_str(), scene == chosen ) ) {
                mSettings.mFirstScene = scene;
                mSettings.mLeftOut.erase( eastl::remove( mSettings.mLeftOut.begin(), mSettings.mLeftOut.end(), scene ), mSettings.mLeftOut.end() );
            }

            imgui::widget::TooltipText( GetShownPath( scene ) );
            ImGui::PopID();
        }

        ImGui::EndCombo();
    }

    auto ExportPanel::DrawSystem( const ExportSystem system ) -> void {
        const auto index{ static_cast<usize>( system ) };
        const auto start{ ImGui::GetCursorPosX() };
        const auto *title{ project::GetExportSystemTitle( system ) };
        bool isWanted{ mSettings.IsFor( system ) };

        // Phones run no servers.
        const bool isImpossible{ system == ExportSystem::eAndroid && mSettings.mKind == ExportKind::eServer };
        ImGui::PushID( title );
        ImGui::BeginDisabled( isImpossible );

        if ( imgui::widget::CheckBox( "##Wanted", isWanted ) ) {
            mSettings.SetFor( system, isWanted );
        }

        ImGui::SameLine();
        const auto names{ ImGui::GetCursorPosX() };
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( title );

        // The words belong to the box.
        if ( ImGui::IsItemClicked() ) {
            mSettings.SetFor( system, !isWanted );
        }

        ImGui::EndDisabled();
        GoTo( names + ImGui::GetFontSize() * kSystemWidth );
        ImGui::AlignTextToFramePadding();

        if ( system == project::GetHostSystem() ) {
            const auto program{ project::MakeProgramName( mSettings.mName.empty() ? mProject->GetName() : eastl::string_view{ mSettings.mName } ) };
            DrawQuiet( system == ExportSystem::eWindows ? program + ".exe" : program );
            ImGui::PopID();
            return;
        }

        const auto pick{ [&] {
            if ( const auto folder{ filesystem::OpenFolderDialog() }; !folder.IsEmpty() ) {
                mState->mPlayerFolders[index] = folder;
                mIsSearchWanted = true;
            }
        } };

        if ( !mHasFindings ) {
            DrawQuiet( "..." );
        }
        else if ( const auto &player{ GetPlayer( system ) }; player.IsValid() ) {
            const auto &change{ MKT_LOC( "export_player_change" ) };
            const auto linkWidth{ ImGui::CalcTextSize( change.c_str() ).x + ImGui::GetStyle().ItemSpacing.x };
            const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };
            const auto &chosen{ mState->mPlayerFolders[index] };
            const auto text{ FormatText( "export_player_from", chosen.IsEmpty() ? filesystem::Path{ player.mProgram.parent_path() }.GetC_Str() : chosen.GetC_Str() ) };

            ImGui::PushClipRect( ImGui::GetCursorScreenPos(), { ImGui::GetWindowPos().x + end - linkWidth, ImGui::GetCursorScreenPos().y + ImGui::GetFrameHeight() }, true );
            ImGui::TextDisabled( "%s", text.c_str() );
            ImGui::PopClipRect();
            imgui::widget::TooltipText( text );
            GoTo( end - linkWidth + ImGui::GetStyle().ItemSpacing.x );

            if ( DrawLink( change ) ) {
                pick();
            }
        }
        else {
            // A finished player is needed, and nothing is loaded from the web without a click.
            if ( DrawLink( MKT_LOC( "export_player_choose" ) ) ) {
                pick();
            }

            imgui::widget::TooltipText( GetPlayerHelp( system ) );

            // No release has the one for phones yet.
            if ( system != ExportSystem::eAndroid ) {
                ImGui::SameLine();

                if ( DrawLink( MKT_LOC( "export_player_get" ) ) ) {
                    filesystem::OpenInBrowser( kReleasesUrl );
                }

                imgui::widget::TooltipText( kReleasesUrl );
            }
        }

        ImGui::SetCursorPosX( start );
        ImGui::PopID();
    }

    auto ExportPanel::DrawSystems() -> void {
        {
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetTickPadding() };
            DrawSystem( ExportSystem::eWindows );
            DrawSystem( ExportSystem::eLinux );
            DrawSystem( ExportSystem::eAndroid );
        }

        if ( mSettings.IsFor( ExportSystem::eAndroid ) ) {
            DrawLine();
            DrawPhoneChoices();
        }
    }

    auto ExportPanel::DrawPhoneChoices() -> void {
        const auto size{ ImGui::GetFrameHeight() };
        const auto name{ project::GetExportName( *mProject ) };
        StartRow( "export_phone_id", kNameWidth );
        ImGui::SetNextItemWidth( -FLT_MIN );
        ( void )DrawTextField( "##PhoneId", project::MakeAndroidId( name ).c_str(), mSettings.mAndroidId );
        imgui::widget::TooltipText( MKT_LOC( "export_phone_id_help" ) );

        StartRow( "export_held", kNameWidth );
        ImGui::SetNextItemWidth( ImGui::GetFontSize() * kChoiceWidth );

        if ( auto held{ static_cast<usize>( mSettings.mOrientation ) }; DrawChoice( "##Held", kOrientationKeys, held ) ) {
            mSettings.mOrientation = static_cast<project::ExportOrientation>( held );
        }

        StartRow( "export_phone_key", kNameWidth );
        ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - size - ImGui::GetStyle().ItemSpacing.x );
        ( void )DrawTextField( "##PhoneKey", MKT_LOC( "export_phone_key_none" ).c_str(), mKeyText );

        if ( ImGui::IsItemDeactivatedAfterEdit() ) {
            mSettings.mAndroidKey = mKeyText.empty() ? filesystem::Path{} : filesystem::Path{ mKeyText }.ToAbsolute();
            mKeyText = mSettings.mAndroidKey.GetPath();
        }

        imgui::widget::TooltipText( MKT_LOC( "export_phone_key_help" ) );
        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##PickKey", ICON_MD_FOLDER_OPEN, { size, size } ) ) {
            if ( const auto file{ filesystem::OpenFileDialog( { { MKT_LOC( "export_phone_key" ).c_str(), kKeyPatterns } } ) }; !file.IsEmpty() ) {
                mSettings.mAndroidKey = file;
                mKeyText = file.GetPath();
            }
        }

        imgui::widget::TooltipText( MKT_LOC( "project_setup_browse" ) );

        if ( mSettings.mAndroidKey.IsEmpty() ) {
            return;
        }

        StartRow( "export_phone_password", kNameWidth );
        ImGui::SetNextItemWidth( -FLT_MIN );
        ImGui::InputText( "##PhonePassword", mKeyPassword.data(), mKeyPassword.capacity() + 1, ImGuiInputTextFlags_Password | ImGuiInputTextFlags_CallbackResize, ResizeText, &mKeyPassword );
        imgui::widget::TooltipText( MKT_LOC( "export_phone_password_help" ) );
    }

    auto ExportPanel::DrawFolder() -> void {
        const auto size{ ImGui::GetFrameHeight() };
        const auto standard{ project::GetExportFolder( *mProject ) };
        StartRow( "export_folder", kNameWidth );
        ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - size - ImGui::GetStyle().ItemSpacing.x );
        ( void )DrawTextField( "##Folder", standard.GetC_Str(), mFolderText );

        if ( ImGui::IsItemDeactivatedAfterEdit() ) {
            mSettings.mFolder = mFolderText.empty() ? filesystem::Path{} : filesystem::Path{ mFolderText }.ToAbsolute();
            mFolderText = mSettings.mFolder.GetPath();
        }

        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##PickFolder", ICON_MD_FOLDER_OPEN, { size, size } ) ) {
            if ( const auto folder{ filesystem::OpenFolderDialog() }; !folder.IsEmpty() ) {
                mSettings.mFolder = folder;
                mFolderText = folder.GetPath();
            }
        }

        imgui::widget::TooltipText( MKT_LOC( "project_setup_browse" ) );

        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetTickPadding() };
        imgui::widget::CheckBox( "##Packed", mSettings.mIsPacked );
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( MKT_LOC( "export_packed" ).c_str() );

        if ( ImGui::IsItemClicked() ) {
            mSettings.mIsPacked = !mSettings.mIsPacked;
        }

        imgui::widget::TooltipText( MKT_LOC( "export_packed_help" ) );
    }

    auto ExportPanel::DrawChoices() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto iconSize{ glm::max( fontSize * kIconSize, ImGui::GetFrameHeight() * 3.0f + ImGui::GetStyle().ItemSpacing.y * 2.0f ) };
        DrawIcon( iconSize );
        ImGui::SameLine( 0.0f, fontSize * kPadding );
        ImGui::BeginGroup();
        StartRow( "export_name", kNameWidth );
        ImGui::SetNextItemWidth( -FLT_MIN );
        ( void )DrawTextField( "##Name", eastl::string{ mProject->GetName() }.c_str(), mSettings.mName );
        StartRow( "export_version", kNameWidth );
        ImGui::SetNextItemWidth( fontSize * kButtonWidth );
        ( void )DrawTextField( "##Version", "0.1.0", mSettings.mVersion );
        StartRow( "export_first_scene", kNameWidth );
        ImGui::SetNextItemWidth( -FLT_MIN );
        DrawFirstScene();
        ImGui::EndGroup();
        DrawLine();

        StartRow( "export_kind", kWideNameWidth );
        ImGui::SetNextItemWidth( fontSize * kChoiceWidth );

        if ( auto kind{ static_cast<usize>( mSettings.mKind ) }; DrawChoice( "##Kind", kKindKeys, kind ) ) {
            mSettings.mKind = static_cast<ExportKind>( kind );
        }

        imgui::widget::TooltipText( MKT_LOC( "export_kind_help" ) );
        StartRow( "export_quality", kWideNameWidth );
        ImGui::SetNextItemWidth( fontSize * kChoiceWidth );
        ImGui::BeginDisabled( !mProject->GetCompressTextures() );

        if ( auto quality{ static_cast<usize>( mSettings.mTextureQuality ) }; DrawChoice( "##Quality", kQualityKeys, quality ) ) {
            mSettings.mTextureQuality = static_cast<asset::EncodeQuality>( quality );
        }

        ImGui::EndDisabled();
        imgui::widget::TooltipText( MKT_LOC( mProject->GetCompressTextures() ? "export_quality_help" : "export_quality_off" ) );
        DrawLine();
        DrawSystems();
        DrawLine();
        DrawFolder();
    }

    // ---------------------------------------------------------------- What to look at

    auto ExportPanel::GetShownPath( const filesystem::Path &file ) const -> eastl::string {
        const auto folder{ ToFilesystem( mProject->GetLocation() ).parent_path() };
        const auto relative{ ToFilesystem( file ).lexically_relative( folder ) };
        const bool isInside{ !relative.empty() && *relative.begin() != ".." };
        return eastl::string{ isInside ? filesystem::Path{ relative }.GetPath() : file.GetPath() };
    }

    // The first line that says more than "runs as native code".
    static auto GetFirstError( const eastl::string &output ) -> eastl::string {
        static constexpr eastl::string_view kMark{ "yntax" }; // "Syntax error", "SyntaxError"
        usize start{};

        while ( start < output.size() ) {
            const auto end{ glm::min( output.find( '\n', start ), output.size() ) };
            const auto line{ output.substr( start, end - start ) };

            if ( line.find( kMark.data() ) != eastl::string::npos ) {
                return line;
            }

            start = end + 1;
        }

        return output.substr( 0, output.find( '\n' ) );
    }

    auto ExportPanel::MakeNote( const project::ExportIssue &issue ) -> Note {
        const auto file{ GetFileName( issue.mFile ) };
        const auto user{ GetFileName( issue.mUser ) };
        Note note{
            .mIcon = issue.IsError() ? ICON_MD_ERROR_OUTLINE : ICON_MD_WARNING,
            .mColor = imgui::GetColor( issue.IsError() ? imgui::ThemeColor::eError : imgui::ThemeColor::eWarning ),
            .mPath = issue.mFile.IsEmpty() ? eastl::string{} : GetShownPath( issue.mFile ),
        };
        const auto show{ [path = issue.mFile] { filesystem::OpenInExplorer( path ); } };

        switch ( issue.mKind ) {
            case ExportIssueKind::eNoFirstScene:
                note.mWhat = MKT_LOC( "export_note_no_scene" );
                note.mWhy = MKT_LOC( "export_note_no_scene_why" );
                break;
            case ExportIssueKind::eUnreadableFile:
                note.mWhat = FormatText( "export_note_unreadable", file.c_str() );
                note.mWhy = issue.mDetail;
                note.mAction = MKT_LOC( "export_show" );
                note.mOnAction = show;
                break;
            case ExportIssueKind::eOutsideFile:
                note.mWhat = FormatText( "export_note_outside", file.c_str() );
                note.mWhy = FormatText( "export_note_outside_why", user.c_str() );
                note.mAction = MKT_LOC( "export_show" );
                note.mOnAction = show;
                break;
            case ExportIssueKind::eUnbuiltScripts:
                note.mWhat = MKT_LOC( "export_note_unbuilt" );
                note.mWhy = MKT_LOC( "export_note_unbuilt_why" );
                note.mAction = MKT_LOC( "export_show_compiler" );
                note.mOnAction = mShowCompiler;
                break;
            case ExportIssueKind::eBrokenScript: {
                const auto error{ GetFirstError( issue.mDetail ) };
                const auto script{ error.substr( 0, error.find( '(' ) ) };
                note.mWhat = MKT_LOC( "export_note_script" );
                note.mWhy = error;
                note.mAction = MKT_LOC( "export_open_script" );
                note.mOnAction = [this, path = filesystem::Path{ ToFilesystem( issue.mFile ) / ToFilesystem( filesystem::Path{ script } ) }] {
                    mState->mOpen.mScript.Request( path );
                };
                note.mPath = issue.mDetail;
                break;
            }
            case ExportIssueKind::eNeededFile:
            case ExportIssueKind::eMissingFile: {
                const bool isScene{ filesystem::InferFileTypeFromPath( issue.mUser ) == filesystem::FileType::eMikoto_Scene };
                note.mWhat = FormatText( "export_note_missing", file.c_str() );
                note.mWhy = FormatText( issue.IsError() ? "export_note_needed_why" : "export_note_missing_why", user.c_str() );
                note.mAction = isScene ? FormatText( "export_open", GetSceneName( issue.mUser ).c_str() ) : FormatText( "export_show_file", user.c_str() );
                note.mOnAction = [this, isScene, path = issue.mUser] {
                    isScene ? mState->mCommands.mOpenScene( path ) : filesystem::OpenInExplorer( path );
                };
                break;
            }
            case ExportIssueKind::eNativeScripts:
                note.mWhat = FormatText( "export_note_native", issue.mDetail.c_str() );
                note.mWhy = MKT_LOC( "export_note_native_why" );
                break;
            case ExportIssueKind::eManagedScripts:
                note.mWhat = FormatText( "export_note_managed", issue.mDetail.c_str() );
                note.mWhy = MKT_LOC( "export_note_managed_why" );
                break;
            case ExportIssueKind::eUnusedScene:
                note.mWhat = FormatText( "export_note_unused", GetSceneName( issue.mFile ).c_str() );
                note.mWhy = MKT_LOC( "export_note_unused_why" );
                note.mAction = MKT_LOC( "export_leave_out" );
                note.mOnAction = [this, path = issue.mFile] {
                    mSettings.mLeftOut.push_back( path );
                };
                break;
        }

        return note;
    }

    // Without a player there is no game.
    auto ExportPanel::AddPlayerNotes( eastl::vector<Note> &notes ) const -> void {
        for ( u32 index{}; index < project::kExportSystemCount; ++index ) {
            const auto system{ static_cast<ExportSystem>( index ) };
            const auto *title{ project::GetExportSystemTitle( system ) };
            const bool isHost{ system == project::GetHostSystem() };

            // The one for this system makes the games for the others, too.
            if ( !isHost && !mSettings.IsFor( system ) ) {
                continue;
            }

            if ( !GetPlayer( system ).IsValid() ) {
                notes.push_back( {
                    .mIcon = ICON_MD_ERROR_OUTLINE,
                    .mColor = imgui::GetColor( imgui::ThemeColor::eError ),
                    .mWhat = FormatText( "export_note_no_player", title ),
                    .mWhy = isHost ? MKT_LOC( "export_note_no_player_here" ) : GetPlayerHelp( system ),
                } );
            }
            else if ( mFindings.mIsOtherVersion[index] ) {
                notes.push_back( {
                    .mIcon = ICON_MD_WARNING,
                    .mColor = imgui::GetColor( imgui::ThemeColor::eWarning ),
                    .mWhat = FormatText( "export_note_other_version", title ),
                    .mWhy = MKT_LOC( "export_note_other_version_why" ),
                } );
            }
        }
    }

    auto ExportPanel::MakeNotes() -> eastl::vector<Note> {
        eastl::vector<Note> notes{};
        AddPlayerNotes( notes );

        for ( const auto &issue: mFindings.mReport.mIssues ) {
            // Decided since the last look.
            const bool isLeftOut{ issue.mKind == ExportIssueKind::eUnusedScene && eastl::find( mSettings.mLeftOut.begin(), mSettings.mLeftOut.end(), issue.mFile ) != mSettings.mLeftOut.end() };

            if ( !isLeftOut ) {
                notes.push_back( MakeNote( issue ) );
            }
        }

        return notes;
    }

    auto ExportPanel::DrawNote( const Note &note ) -> void {
        const auto start{ ImGui::GetCursorPosX() };
        ImGui::TextColored( note.mColor, "%s", note.mIcon );
        GoTo( start + ImGui::GetFontSize() * 2.0f );
        ImGui::BeginGroup();
        ImGui::TextWrapped( "%s", note.mWhat.c_str() );

        if ( !note.mPath.empty() ) {
            imgui::widget::TooltipText( note.mPath );
        }

        DrawQuiet( note.mWhy, true );

        if ( !note.mAction.empty() && DrawLink( note.mAction ) ) {
            note.mOnAction();
        }

        ImGui::EndGroup();
        ImGui::Dummy( { 0.0f, ImGui::GetFontSize() * 0.5f } );
    }

    auto ExportPanel::DrawNotes() -> void {
        const auto &report{ mFindings.mReport };
        const auto notes{ mHasFindings ? MakeNotes() : eastl::vector<Note>{} };
        const auto sceneCount{ report.mSceneCount };
        const auto counts{ FormatText( "export_counts", sceneCount, report.mScriptCount, report.mTextureCount, report.mSoundCount ) };
        const auto lower{ ImGui::CalcTextSize( counts.c_str(), nullptr, false, ImGui::GetContentRegionAvail().x ).y + ImGui::GetStyle().ItemSpacing.y * 4.0f };
        const auto size{ ImGui::GetFrameHeight() };
        const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };

        ImGui::AlignTextToFramePadding();
        imgui::widget::StrongText( !mHasFindings || mSearch ? MKT_LOC( "export_looking" ).c_str() :
            notes.empty() ? MKT_LOC( "export_all_well" ).c_str() : notes.size() == 1 ? MKT_LOC( "export_one_note" ).c_str() : FormatText( "export_notes", notes.size() ).c_str() );
        GoTo( end - size );
        ImGui::BeginDisabled( mSearch != nullptr );

        if ( imgui::widget::IconButton( "##LookAgain", ICON_MD_REFRESH, { size, size } ) ) {
            mIsSearchWanted = true;
        }

        ImGui::EndDisabled();
        imgui::widget::TooltipText( MKT_LOC( "export_look_again" ) );

        if ( ImGui::BeginChild( "##Notes", { 0.0f, -lower } ) ) {
            for ( usize index{}; index < notes.size(); ++index ) {
                ImGui::PushID( static_cast<int>( index ) );
                DrawNote( notes[index] );
                ImGui::PopID();
            }

            // What stays at home can come along again.
            for ( usize index{}; index < mSettings.mLeftOut.size(); ++index ) {
                ImGui::PushID( static_cast<int>( notes.size() + index ) );
                DrawNote( {
                    .mIcon = ICON_MD_BLOCK,
                    .mColor = imgui::widget::GetQuietTextColor(),
                    .mWhat = FormatText( "export_note_left_out", GetSceneName( mSettings.mLeftOut[index] ).c_str() ),
                    .mAction = MKT_LOC( "export_take_along" ),
                    .mOnAction = [this, path = mSettings.mLeftOut[index]] {
                        mSettings.mLeftOut.erase( eastl::remove( mSettings.mLeftOut.begin(), mSettings.mLeftOut.end(), path ), mSettings.mLeftOut.end() );
                        mIsSearchWanted = true;
                    },
                    .mPath = GetShownPath( mSettings.mLeftOut[index] ),
                } );
                ImGui::PopID();
            }
        }

        ImGui::EndChild();
        ImGui::Separator();
        ImGui::Spacing();

        if ( mHasFindings ) {
            DrawQuiet( counts, true );
        }
    }

    // ---------------------------------------------------------------- While it is made, and afterwards

    auto ExportPanel::IsStepWanted( const ExportStep step ) const -> bool {
        switch ( step ) {
            case ExportStep::eTextures:
                return mProject->GetCompressTextures();
            case ExportStep::eWindows:
            case ExportStep::eLinux:
            case ExportStep::eAndroid:
                return eastl::any_of( mSystems.begin(), mSystems.end(), [step]( const ExportSystem system ) { return project::GetExportStep( system ) == step; } );
            default:
                return true;
        }
    }

    auto ExportPanel::DrawProgress( const ExportJobState &job ) -> void {
        const auto current{ job.mStep ? static_cast<u32>( *job.mStep ) : 0 };
        u32 count{};
        u32 before{};

        for ( u32 step{}; step < project::kExportStepCount; ++step ) {
            const bool isWanted{ IsStepWanted( static_cast<ExportStep>( step ) ) };
            count += isWanted ? 1 : 0;
            before += isWanted && step < current ? 1 : 0;
        }

        // Every step is as long as the others on the bar, as nobody knows how long they take.
        const auto &now{ job.mSteps[current] };
        const auto share{ now.mTotal > 0 ? static_cast<f32>( now.mDone ) / static_cast<f32>( now.mTotal ) : 0.0f };
        const auto done{ ( static_cast<f32>( before ) + share ) / static_cast<f32>( count ) };
        const auto percent{ string::Format( "{:.0f} %", done * 100.0f ) };
        const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };
        const auto fontSize{ ImGui::GetFontSize() };

        DrawTitle( MKT_LOC( kStepKeys[current] ) );
        GoTo( end - ImGui::CalcTextSize( percent.c_str() ).x );
        DrawQuiet( percent );
        ImGui::Spacing();

        const auto minimum{ ImGui::GetCursorScreenPos() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto height{ fontSize * kBarHeight };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( minimum, { minimum.x + width, minimum.y + height }, ImGui::GetColorU32( ImGuiCol_FrameBg ), height * 0.5f );
        draw->AddRectFilled( minimum, { minimum.x + glm::max( width * done, height ), minimum.y + height }, imgui::GetColorU32( imgui::ThemeColor::eAccent ), height * 0.5f );
        ImGui::Dummy( { width, height } );
        ImGui::Dummy( { 0.0f, fontSize * 0.5f } );

        for ( u32 step{}; step < project::kExportStepCount; ++step ) {
            if ( !IsStepWanted( static_cast<ExportStep>( step ) ) ) {
                continue;
            }

            const auto &progress{ job.mSteps[step] };
            const bool isDone{ step < current };
            const bool isNow{ step == current };
            const auto color{ isDone ? imgui::GetColor( imgui::ThemeColor::eSuccess ) : isNow ? imgui::GetColor( imgui::ThemeColor::eAccent ) : imgui::widget::GetQuietTextColor() };
            const auto start{ ImGui::GetCursorPosX() };
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored( color, "%s", isDone ? ICON_MD_CHECK : isNow ? ICON_MD_CHEVRON_RIGHT : ICON_MD_REMOVE );
            GoTo( start + fontSize * 2.3f );
            ImGui::TextColored( isDone || isNow ? ImGui::GetStyleColorVec4( ImGuiCol_Text ) : imgui::widget::GetQuietTextColor(), "%s", MKT_LOC( kStepKeys[step] ).c_str() );
            GoTo( start + fontSize * kStepNameWidth );

            // Both systems count megabytes there, and the last step of the scripts says how many were looked at.
            if ( progress.mTotal > 1 && ( isDone || isNow ) && step < static_cast<u32>( ExportStep::eShaders ) ) {
                DrawQuiet( step == 0 ? FormatText( "export_checked", progress.mTotal ) : FormatText( "export_of", progress.mDone, progress.mTotal ) );
            }
            else {
                DrawQuiet( isDone ? MKT_LOC( "export_done" ) : eastl::string{} );
            }
        }
    }

    auto ExportPanel::DrawFailure( const ExportJobState &job ) const -> void {
        DrawTitle( MKT_LOC( "export_failed" ) );
        ImGui::Spacing();
        ImGui::TextWrapped( "%s", job.mError.c_str() );
    }

    auto ExportPanel::GetResult( const ExportSystem system ) const -> fs::path {
        auto game{ ToFilesystem( project::GetExportFolder( *mProject ) ) / ToFilesystem( filesystem::Path{ project::GetExportFileName( *mProject, system ) } ) };

        // Phones get one file in any case.
        if ( system == ExportSystem::eAndroid ) {
            return game += ".apk";
        }

        std::error_code error{};
        const auto packed{ fs::path{ game } += system == ExportSystem::eWindows ? ".zip" : ".tar.gz" };
        return mSettings.mIsPacked && fs::is_regular_file( packed, error ) ? packed : game;
    }

    auto ExportPanel::DrawResults() -> void {
        const auto folder{ ToFilesystem( project::GetExportFolder( *mProject ) ) };
        const auto fontSize{ ImGui::GetFontSize() };
        DrawTitle( FormatText( "export_ready", project::GetExportName( *mProject ).c_str(), mSettings.mVersion.c_str() ) );
        DrawQuiet( eastl::string{ filesystem::Path{ folder }.GetPath() } );
        ImGui::Spacing();

        for ( const auto system: mSystems ) {
            const auto *title{ project::GetExportSystemTitle( system ) };
            const auto file{ GetResult( system ) };
            std::error_code error{};
            const bool isPacked{ fs::is_regular_file( file, error ) };
            const auto bytes{ isPacked ? fs::file_size( file, error ) : 0 };
            const imgui::ImGuiScopedColor background{ ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_Tab ) };
            const imgui::ImGuiScopedStyleVar inset{ ImGuiStyleVar_WindowPadding, ImVec2{ fontSize * 1.2f, fontSize } };
            const imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_ChildRounding, fontSize * kIconRounding };

            if ( ImGui::BeginChild( title, {}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
                const auto &show{ MKT_LOC( "export_open_folder" ) };
                const bool isPhone{ system == ExportSystem::eAndroid };
                const auto &run{ MKT_LOC( isPhone ? "export_run_phone" : "export_run" ) };
                const auto button{ glm::max( ImGui::CalcTextSize( show.c_str() ).x, ImGui::CalcTextSize( run.c_str() ).x ) + ImGui::GetStyle().FramePadding.x * 3.0f };
                const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };
                const bool isHere{ system == project::GetHostSystem() };
                const bool canRun{ isHere || isPhone };
                const auto rowHeight{ ImGui::GetTextLineHeight() * 2.0f + ImGui::GetStyle().ItemSpacing.y };
                const auto top{ ImGui::GetCursorPosY() };
                ImGui::BeginGroup();
                imgui::widget::StrongText( title );
                const auto name{ GetFileName( filesystem::Path{ file } ) };
                DrawQuiet( isPacked ? string::Format( "{}, {}", name, FormatMemory( bytes ).c_str() ) : name );
                ImGui::EndGroup();
                ImGui::SetCursorPos( { end - button * ( canRun ? 2.0f : 1.0f ) - ( canRun ? ImGui::GetStyle().ItemSpacing.x : 0.0f ), top + ( rowHeight - ImGui::GetFrameHeight() ) * 0.5f } );

                if ( isPhone ) {
                    ImGui::BeginDisabled( mPhoneTool.empty() );

                    if ( ImGui::Button( run.c_str(), { button, 0.0f } ) ) {
                        const auto exported{ project::GetExportName( *mProject ) };
                        RunOnPhones( *mTasks, mPhoneTool, file, mSettings.mAndroidId.empty() ? project::MakeAndroidId( exported ) : mSettings.mAndroidId, FormatText( "export_phone_task", exported.c_str() ) );
                    }

                    ImGui::EndDisabled();
                    imgui::widget::TooltipText( MKT_LOC( mPhoneTool.empty() ? "export_phone_no_tool" : "export_run_phone_help" ) );
                    ImGui::SameLine();
                }
                else if ( isHere ) {
                    if ( ImGui::Button( run.c_str(), { button, 0.0f } ) ) {
                        const auto game{ folder / ToFilesystem( filesystem::Path{ project::GetExportFileName( *mProject, system ) } ) };
                        const auto program{ game / ToFilesystem( filesystem::Path{ project::MakeProgramName( project::GetExportName( *mProject ) ) + ( system == ExportSystem::eWindows ? ".exe" : "" ) } ) };
                        ( void )platform::StartProgram( { .mArguments = { filesystem::Path{ program }.GetC_Str() } } );
                    }

                    ImGui::SameLine();
                }

                if ( ImGui::Button( show.c_str(), { button, 0.0f } ) ) {
                    filesystem::OpenInExplorer( filesystem::Path{ file } );
                }
            }

            ImGui::EndChild();
            ImGui::Spacing();
        }
    }

    auto ExportPanel::DrawFooter( const ExportJobState &job ) -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto height{ ImGui::GetFrameHeight() + 8.0f };
        const auto gap{ ImGui::GetStyle().ItemSpacing.x };
        const auto end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };
        const auto top{ ImGui::GetCursorPosY() };
        const auto getWidth{ [&]( const eastl::string &name ) { return glm::max( fontSize * kButtonWidth, ImGui::CalcTextSize( name.c_str() ).x + ImGui::GetStyle().FramePadding.x * 4.0f ); } };
        const bool isMade{ mStage == Stage::eFinished && job.mError.empty() };

        const auto &second{ MKT_LOC( mStage == Stage::eRunning ? "export_stop" : mStage == Stage::eFinished ? "export_back" : "editor_layer_cancel" ) };
        const auto &main{ MKT_LOC( mStage == Stage::eFinished ? "export_close" : "export_start" ) };
        const bool hasMain{ mStage != Stage::eRunning };
        const auto mainWidth{ hasMain ? getWidth( main ) : 0.0f };
        const auto secondWidth{ getWidth( second ) };
        const auto buttons{ end - secondWidth - ( hasMain ? mainWidth + gap : 0.0f ) };

        // What there is to know now.
        const auto *obstacle{ mStage == Stage::eChoosing ? GetObstacle() : "" };
        eastl::string text{};

        if ( mStage == Stage::eSaving ) {
            text = MKT_LOC( "export_saving" );
        }
        else if ( mStage == Stage::eRunning ) {
            text = MKT_LOC( "export_go_on" );
        }
        else if ( isMade ) {
            const auto seconds{ static_cast<u32>( job.mSeconds ) };
            text = seconds < 60 ? FormatText( "export_took_seconds", glm::max( seconds, 1u ) ) : FormatText( "export_took_minutes", seconds / 60, seconds % 60 );
        }
        else if ( *obstacle != '\0' ) {
            text = MKT_LOC( obstacle );
        }
        else if ( mStage == Stage::eChoosing && mState->mHasUnsavedChanges ) {
            text = MKT_LOC( "export_saves_first" );
        }

        ImGui::SetCursorPosY( top + ( height - ImGui::GetTextLineHeight() ) * 0.5f );
        ImGui::PushClipRect( ImGui::GetCursorScreenPos(), { ImGui::GetWindowPos().x + buttons - gap, ImGui::GetCursorScreenPos().y + height }, true );
        ImGui::TextDisabled( "%s", text.c_str() );
        ImGui::PopClipRect();
        ImGui::SetCursorPos( { buttons, top } );

        if ( ImGui::Button( second.c_str(), { secondWidth, height } ) ) {
            if ( mStage == Stage::eRunning ) {
                mTasks->Cancel( kExportTask );
            }
            else if ( mStage == Stage::eFinished ) {
                mStage = Stage::eChoosing;
                mIsSearchWanted = true;
            }
            else {
                mStage = Stage::eChoosing;
                SetVisible( false );
            }
        }

        if ( !hasMain ) {
            return;
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( mStage == Stage::eSaving || *obstacle != '\0' );

        if ( imgui::widget::AccentButton( main.c_str(), { mainWidth, height } ) ) {
            if ( mStage == Stage::eFinished ) {
                mStage = Stage::eChoosing;
                SetVisible( false );
            }
            else {
                // The project goes on with the scene that was opened last, and the game shouldn't follow it there.
                if ( mSettings.mFirstScene.IsEmpty() ) {
                    mSettings.mFirstScene = mProject->GetScenePath();
                }

                Apply();
                mState->mHasUnsavedChanges |= mProject->HasUnsavedChanges();
                mSavingFrames = 0;
                mStage = Stage::eSaving;

                if ( mState->mHasUnsavedChanges ) {
                    mSaveProject();
                }
            }
        }

        ImGui::EndDisabled();
    }

    auto ExportPanel::DrawContents() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto footer{ mFooterHeight > 0.0f ? mFooterHeight : fontSize * 4.5f };
        const auto job{ mJob ? mJob->GetState() : ExportJobState{} };
        const ImVec2 padding{ fontSize * kPadding, fontSize * kPadding };
        const ImVec2 widePadding{ fontSize * kWidePadding, fontSize * kWidePadding * 0.8f };
        const imgui::ImGuiScopedStyleVar fields{ ImGuiStyleVar_FramePadding, imgui::widget::GetFieldPadding() };
        const bool isChoosing{ mStage == Stage::eChoosing || mStage == Stage::eSaving };

        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, isChoosing ? padding : widePadding );
        const bool isShown{ ImGui::BeginChild( "##Body", { isChoosing ? -fontSize * kNotesWidth : 0.0f, -footer }, ImGuiChildFlags_AlwaysUseWindowPadding ) };
        ImGui::PopStyleVar();

        if ( isShown ) {
            if ( isChoosing ) {
                ImGui::BeginDisabled( mStage == Stage::eSaving );
                DrawChoices();
                ImGui::EndDisabled();
            }
            else if ( mStage == Stage::eRunning ) {
                DrawProgress( job );
            }
            else if ( !job.mError.empty() ) {
                DrawFailure( job );
            }
            else {
                DrawResults();
            }
        }

        ImGui::EndChild();

        if ( isChoosing ) {
            ImGui::SameLine( 0.0f, 0.0f );

            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, padding );
            ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_Tab ) );
            const bool hasNotes{ ImGui::BeginChild( "##Side", { 0.0f, -footer }, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) };
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();

            if ( hasNotes ) {
                DrawNotes();
            }

            ImGui::EndChild();
        }

        ImGui::SetCursorPosY( ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y );
        const auto line{ ImGui::GetCursorScreenPos() };
        ImGui::GetWindowDrawList()->AddLine( line, { line.x + ImGui::GetContentRegionAvail().x, line.y }, ImGui::GetColorU32( ImGuiCol_Border ) );
        const auto top{ ImGui::GetCursorPosY() };
        ImGui::SetCursorPos( { ImGui::GetCursorPosX() + padding.x, top + padding.y * 0.8f } );
        ImGui::PushItemWidth( -padding.x );
        ImGui::BeginChild( "##Footer", { -padding.x, ImGui::GetFrameHeight() + 8.0f } );
        DrawFooter( job );
        ImGui::EndChild();
        ImGui::PopItemWidth();
        mFooterHeight = ImGui::GetFrameHeight() + 8.0f + padding.y * 1.6f;
    }

    auto ExportPanel::OnRender( const f32 ) -> void {
        MKT_BEGIN_PROFILER();
        mProject = mGetProject();

        if ( !mProject ) {
            return;
        }

        // Another project has settings of its own.
        if ( mShownProject != mProject->GetLocation() && mStage != Stage::eRunning ) {
            mShownProject = mProject->GetLocation();
            mSettings = mProject->GetExportSettings();
            mFolderText = mSettings.mFolder.GetPath();
            mKeyText = mSettings.mAndroidKey.GetPath();
            mKeyPassword.clear();
            mFindings = {};
            mHasFindings = false;
            mStage = Stage::eChoosing;
            mJob.reset();
            mIsSearchWanted = mPanelIsVisible;
        }

        UpdateStage();
        TakeSearch();

        if ( !mPanelIsVisible ) {
            return;
        }

        if ( mIsSearchWanted && !mSearch && mStage == Stage::eChoosing ) {
            StartSearch();
        }

        const auto fontSize{ ImGui::GetFontSize() };
        const PopupStyle style{};
        ImGui::SetNextWindowSize( { fontSize * kWindowWidth, fontSize * kWindowHeight }, ImGuiCond_FirstUseEver );
        ImGui::SetNextWindowSizeConstraints( { fontSize * kSmallestWidth, fontSize * kSmallestHeight }, { FLT_MAX, FLT_MAX } );
        ImGui::SetNextWindowPos( ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, { 0.5f, 0.5f } );

        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking ) };
        ImGui::PopStyleVar();

        if ( isOpen ) {
            DrawContents();

            // At once, but not at every key, so that a name is one change.
            if ( !ImGui::IsAnyItemActive() && mStage == Stage::eChoosing ) {
                Apply();
            }
        }

        ImGui::End();
    }
}// namespace mikoto::editor
