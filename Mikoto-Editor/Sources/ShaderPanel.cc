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

#include <cctype>
#include <cfloat>
#include <exception>
#include <filesystem>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/common.hpp>

#include <imgui.h>

#include <Application/EditorState.hh>
#include <Application/PreviewImage.hh>
#include <Application/PropertyWidgets.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Engine/RuntimeConsole.hh>

#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/ShaderPanel.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Modules/Surfaces/UserShaderWorld.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using graphics::UserShaderHandle;
    using graphics::UserShaderState;
    using imgui::ThemeColor;
    using shaders::ShaderEntryStage;

    static constexpr ImVec2 kPanelSize{ 1240.0f, 780.0f };

    // In font sizes.
    static constexpr f32 kInset{ 0.7f };
    static constexpr f32 kFilesWidth{ 18.0f };
    static constexpr f32 kSideWidth{ 24.0f };
    static constexpr ImVec2 kPictureSize{ 6.5f, 3.8f };
    static constexpr f32 kDotSize{ 0.5f };
    static constexpr f32 kTimeWidth{ 4.0f };
    static constexpr f32 kShownWidth{ 9.0f };
    static constexpr f32 kCountWidth{ 3.6f };
    static constexpr f32 kCreationWidth{ 22.0f };
    static constexpr f32 kProblemsHeight{ 8.0f }; // At most.

    static constexpr f32 kLargestSideShare{ 0.3f }; // Of the window, when it is narrow.
    static constexpr f32 kPictureShare{ 0.5f };     // Of the middle, beside the source.

    // In pixels.
    static constexpr f32 kBarInset{ 4.0f };
    static constexpr f32 kRowGap{ 2.0f };
    static constexpr f32 kPickedLine{ 2.0f };
    static constexpr f32 kActionExtraHeight{ 8.0f }; // As on "Add component".

    static constexpr f32 kProblemsShade{ 0.18f };

    static constexpr f32 kOrbitSpeed{ 0.35f };
    static constexpr f32 kZoomSpeed{ 0.4f };
    static constexpr f32 kSteepestPitch{ 85.0f };
    static constexpr float2 kDistances{ 1.5f, 30.0f };
    static constexpr int kMostVertices{ 1'000'000 };

    static constexpr cstr kCreationPopup{ "NewShader" };
    static constexpr cstr kFirstName{ "NewShader" };
    static constexpr cstr kForbiddenInNames{ "\\/:*?\"<>|" };

    struct NewShader {
        NewAssetType mType{};
        cstr mIcon{};
        cstr mNameKey{};
        cstr mAboutKey{};
    };

    static constexpr eastl::array<NewShader, 3> kNewShaders{ {
        { NewAssetType::eMaterialShader, ICON_MD_BRUSH, "shader_template_material", "shader_template_material_about" },
        { NewAssetType::eComputeShader, ICON_MD_MEMORY, "shader_template_compute", "shader_template_compute_about" },
        { NewAssetType::eScreenEffect, ICON_MD_IMAGE, "shader_template_effect", "shader_template_effect_about" },
    } };

    static auto HasDrawing( const shaders::ShaderReflection &reflection ) -> bool {
        return reflection.FindEntryPoint( ShaderEntryStage::eVertex ) && reflection.FindEntryPoint( ShaderEntryStage::ePixel );
    }

    static auto GetErrorText( const UserShaderHandle &shader ) -> eastl::string {
        const auto count{ FindShaderProblems( shader->GetError() ).size() };
        return count > 1 ? string::Format( fmt::runtime( MKT_LOC( "shader_errors" ).c_str() ), count ) : MKT_LOC( "shader_one_error" );
    }

    // What a file is for, as far as that is known: a shader waits for its turn to be compiled.
    static auto GetKindText( const ShaderFile &file, const UserShaderHandle &shader ) -> eastl::string {
        if ( shader && shader->GetState() == UserShaderState::eReady ) {
            const auto &reflection{ shader->GetReflection() };

            if ( !reflection.mEffects.empty() ) {
                return MKT_LOC( "shader_template_effect" );
            }

            if ( HasDrawing( reflection ) ) {
                return MKT_LOC( "shader_kind_draws" );
            }

            return MKT_LOC( reflection.FindEntryPoint( ShaderEntryStage::eCompute ) ? "shader_kind_computes" : "shader_kind_part" );
        }

        return file.mIsPart ? MKT_LOC( "shader_kind_part" ) : shader && shader->IsCompiling() ? MKT_LOC( "shader_compiling" ) : eastl::string{};
    }

    static auto GetKindIcon( const ShaderFile &file, const UserShaderHandle &shader ) -> cstr {
        if ( shader && !shader->GetReflection().mEffects.empty() ) {
            return ICON_MD_IMAGE;
        }

        if ( shader && shader->GetReflection().FindEntryPoint( ShaderEntryStage::eCompute ) ) {
            return ICON_MD_MEMORY;
        }

        return file.mIsPart ? ICON_MD_LINK : ICON_MD_CODE;
    }

    static auto GetStageName( const ShaderEntryStage stage ) -> eastl::string {
        switch ( stage ) {
            case ShaderEntryStage::eCompute: return MKT_LOC( "shader_stage_compute" );
            case ShaderEntryStage::eVertex: return MKT_LOC( "shader_stage_vertex" );
            case ShaderEntryStage::ePixel: return MKT_LOC( "shader_stage_pixel" );
            default: return MKT_LOC( "shader_stage_other" );
        }
    }

    static auto GetStageIcon( const ShaderEntryStage stage ) -> cstr {
        switch ( stage ) {
            case ShaderEntryStage::eCompute: return ICON_MD_MEMORY;
            case ShaderEntryStage::eVertex: return ICON_MD_CHANGE_HISTORY;
            case ShaderEntryStage::ePixel: return ICON_MD_GRID_ON;
            default: return ICON_MD_CODE;
        }
    }

    // ImGui's own room between things, inside the panel's parts that lie side by side without any.
    static auto GetSpacing() -> ImVec2 {
        const auto gap{ kInset * ImGui::GetFontSize() * 0.7f };
        return { gap, gap };
    }

    static auto GetBarRowHeight() -> f32 {
        return ImGui::GetFontSize() + imgui::widget::GetToolbarPadding().y * 2.0f;
    }

    static auto GetBarHeight() -> f32 {
        return GetBarRowHeight() + kBarInset * 2.0f;
    }

    // A bar over the picture, as wide as what it held in the last frame. What it holds goes into a group.
    static auto BeginBar( const ImVec2 &corner, const f32 width ) -> void {
        ImGui::GetWindowDrawList()->AddRectFilled( corner, { corner.x + width, corner.y + GetBarHeight() }, imgui::GetColorU32( ThemeColor::eOverlayBackground ), ImGui::GetStyle().FrameRounding );
        ImGui::SetCursorScreenPos( { corner.x + kBarInset, corner.y + kBarInset } );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() );
        ImGui::BeginGroup();
    }

    static auto EndBar() -> f32 {
        ImGui::EndGroup();
        ImGui::PopStyleVar();
        return ImGui::GetItemRectSize().x + kBarInset * 2.0f;
    }

    ShaderPanel::ShaderPanel( const ShaderPanelCreateInfo &info )
        : Panel{ "Shaders", "Shaders", info.mGroup, info.mIsToggleable },
          mState{ info.mState },
          mDevice{ info.mDevice } {
        mPanelIsVisible = false;

        mSource.SetLanguage( imgui::TextLanguage::eHlsl );
        mSource.SetReadOnly( true );
    }

    // ---------------------------------------------------------------- The open shader

    auto ShaderPanel::Open( const filesystem::Path &path ) -> void {
        mPath = path;
        mShader = graphics::RenderSystem::Get().GetUserShaders()->Load( path );
        mRevision = 0;
        mError.clear();
        mProblems.clear();
        mSource.ClearMarkers();

        mValues = {};
        mPreviewSettings = {};

        // It may be newer than the last look.
        if ( !mFiles.Find( path ) ) {
            mFiles.Refresh();
            mFiles.Update();
        }

        if ( const auto *file{ mFiles.Find( path ) } ) {
            mPreviewSettings.mDrawsMesh = file->mDrawsMesh;
        }

        if ( mPreview ) {
            mPreview->Restart();
        }
    }

    auto ShaderPanel::RefreshShader() -> void {
        // Gone: what was read last stays. Loading it every frame would fill the Console.
        if ( !mPath.IsFile() ) {
            return;
        }

        // The library forgets its shaders with the project.
        mShader = graphics::RenderSystem::Get().GetUserShaders()->Load( mPath );

        try {
            const auto file{ filesystem::FileService::Get()->LoadFile( mPath ) };

            if ( !file.IsEmpty() && file->GetContentsString() != mSourceText ) {
                mSourceText = file->GetContentsString();
                mSource.SetText( mSourceText );
                mError.clear();
            }
        } catch ( const std::exception & ) {
            mSourceText.clear();
            mSource.SetText( mSourceText );
        }

        if ( mError != mShader->GetError() ) {
            mError = mShader->GetError();
            mProblems = FindShaderProblems( mError );
            mSource.ClearMarkers();

            for ( const auto &problem: mProblems ) {
                if ( filesystem::Path{ problem.mFile.c_str() }.GetAbsolute() == mPath.GetAbsolute() ) {
                    mSource.AddMarker( problem.mLine, imgui::GetColor( ThemeColor::eError ), problem.mMessage );
                }
            }
        }

        if ( mRevision == mShader->GetRevision() ) {
            return;
        }

        mRevision = mShader->GetRevision();
        mValues.mShader = mPath;
        ( void )ChooseShaderPreview( mShader->GetReflection(), mPreviewSettings, mValues.mEffect );
    }

    auto ShaderPanel::CreateShader( const NewAssetType type ) -> void {
        const auto path{ ShaderFiles::GetNewPath( mNewName ) };

        try {
            std::filesystem::create_directories( path.GetPathTyped<std::filesystem::path>().parent_path() );
            CreateNewAsset( type, path );
            Open( path );
        } catch ( const std::exception &error ) {
            engine::RuntimeConsole::Get()->Error( error.what() );
        }
    }

    auto ShaderPanel::ShowFunction( const eastl::string &name ) -> void {
        mView = mView == View::ePicture ? View::eBoth : mView;

        // Its first line in this file. It may also come from one that this file includes.
        const auto isWord{ []( const char letter ) { return std::isalnum( static_cast<unsigned char>( letter ) ) || letter == '_'; } };

        for ( auto place{ mSourceText.find( name ) }; place != eastl::string::npos; place = mSourceText.find( name, place + 1 ) ) {
            const auto after{ place + name.size() };

            if ( place > 0 && !isWord( mSourceText[place - 1] ) && after < mSourceText.size() && !isWord( mSourceText[after] ) ) {
                mSource.ShowLine( static_cast<i32>( eastl::count( mSourceText.begin(), mSourceText.begin() + place, '\n' ) ) );
                return;
            }
        }
    }

    auto ShaderPanel::ShowProblem( const ShaderProblem &problem ) -> void {
        if ( const filesystem::Path file{ problem.mFile.c_str() }; file.GetAbsolute() != mPath.GetAbsolute() ) {
            mState->mOpen.mScript.Request( file );
            return;
        }

        mView = mView == View::ePicture ? View::eBoth : mView;
        mSource.ShowLine( problem.mLine );
    }

    auto ShaderPanel::GetStatus() const -> Status {
        if ( mShader->IsCompiling() ) {
            return { MKT_LOC( "shader_compiling" ), imgui::widget::GetQuietTextColor(), imgui::GetColor( ThemeColor::eWarning ) };
        }

        if ( mShader->GetState() == UserShaderState::eFailed ) {
            return { GetErrorText( mShader ), imgui::GetColor( ThemeColor::eError ), imgui::GetColor( ThemeColor::eError ) };
        }

        return { MKT_LOC( "shader_panel_compiled" ), imgui::widget::GetQuietTextColor(), imgui::GetColor( ThemeColor::eSuccess ) };
    }

    auto ShaderPanel::OnRender( const f32 timeStep ) -> void {
        // The preview needs what the forward renderer has.
        auto *shaders{ graphics::HasUserTables() ? graphics::RenderSystem::Get().GetUserShaders() : nullptr };

        if ( const auto requested{ mState->mOpen.mShader.Take() } ) {
            mPanelIsVisible = true;
            ImGui::SetNextWindowFocus();

            if ( shaders ) {
                Open( *requested );
            }
        }

        if ( const auto renamed{ mState->mOpen.mShaderRename.Take() }; renamed && shaders && mShader ) {
            if ( const auto path{ renamed->Follow( mPath ) }; path != mPath ) {
                mFiles.Refresh();
                Open( path );
            }
        }

        if ( !mPanelIsVisible ) {
            // Their worlds and their renderers cost memory.
            mPreview.reset();
            mPictures.reset();
            return;
        }

        MKT_BEGIN_PROFILER_NAMED();
        ImGui::SetNextWindowSize( kPanelSize, ImGuiCond_FirstUseEver );

        // Its parts reach the window's edges. Each has room of its own inside.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, shaders ? ImVec2{} : ImGui::GetStyle().WindowPadding );
        const bool isOpen{ imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) };
        ImGui::PopStyleVar();

        if ( !isOpen ) {
            ImGui::End();
            return;
        }

        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows );
        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_RootAndChildWindows );

        if ( !shaders ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "shader_not_with_this_graphics_api" ).c_str() );
            ImGui::End();
            return;
        }

        mFiles.Update();

        if ( !mPath.IsEmpty() ) {
            RefreshShader();
        }

        const auto unit{ ImGui::GetFontSize() };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 0.0f, 0.0f } };
        const auto height{ ImGui::GetContentRegionAvail().y };

        if ( imgui::widget::BeginStrip( "##Files", { kFilesWidth * unit, height }, { kInset * unit, kInset * unit }, ImGuiChildFlags_ResizeX ) ) {
            DrawFiles();
        }

        ImGui::EndChild();
        ImGui::SameLine();

        const auto room{ ImGui::GetContentRegionAvail().x };
        const auto sideWidth{ mPath.IsEmpty() ? 0.0f : glm::min( kSideWidth * unit, ImGui::GetWindowWidth() * kLargestSideShare ) };
        DrawMiddle( glm::max( room - sideWidth, 1.0f ), timeStep );

        if ( sideWidth > 0.0f ) {
            ImGui::SameLine();
            DrawSide( height );
        }

        ImGui::End();
    }

    // ---------------------------------------------------------------- The list

    auto ShaderPanel::DrawFiles() -> void {
        // Another project has other shaders.
        if ( !mPictures || mPicturedFolder != mFiles.GetFolder() ) {
            mPictures = eastl::make_unique<ShaderPictures>( mDevice, *mState );
            mPicturedFolder = mFiles.GetFolder();
        }

        {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, GetSpacing() };
            const auto side{ ImGui::GetFrameHeight() };
            imgui::widget::SearchFilter( "##Filter", mFilter, MKT_LOC( "shader_panel_search" ), ImGui::GetContentRegionAvail().x - side - GetSpacing().x );
            ImGui::SameLine();

            if ( imgui::widget::IconButton( "##New", ICON_MD_ADD, { side, side } ) ) {
                mNewName = kFirstName;
                ImGui::OpenPopup( kCreationPopup );
            }

            imgui::widget::TooltipText( MKT_LOC( "shader_new" ) );
            DrawCreation();

            if ( mFiles.GetFiles().empty() ) {
                ImGui::TextWrapped( "%s", MKT_LOC( "shader_panel_no_files" ).c_str() );
            }
        }

        const imgui::ImGuiScopedStyleVar gap{ ImGuiStyleVar_ItemSpacing, ImVec2{ 0.0f, kRowGap } };

        if ( ImGui::BeginChild( "##List" ) ) {
            for ( const auto &file: mFiles.GetFiles() ) {
                if ( mFilter.PassFilter( file.mPath.GetC_Str() ) ) {
                    DrawFile( file );
                }
            }
        }

        ImGui::EndChild();
        mPictures->Update();
    }

    auto ShaderPanel::DrawFile( const ShaderFile &file ) -> void {
        const auto unit{ ImGui::GetFontSize() };
        const auto inset{ kInset * unit * 0.5f };
        const ImVec2 size{ kPictureSize.x * unit, kPictureSize.y * unit };
        const auto origin{ ImGui::GetCursorScreenPos() };
        const bool isOpen{ file.mPath == mPath };

        if ( ImGui::Selectable( ( "##" + eastl::string{ file.mPath.GetC_Str() } ).c_str(), isOpen, ImGuiSelectableFlags_None, { 0.0f, size.y + inset * 2.0f } ) ) {
            Open( file.mPath );
        }

        if ( !ImGui::IsItemVisible() ) {
            return;
        }

        imgui::widget::TooltipText( scripting::ProjectScripts::MakeRelative( file.mPath ) );
        mPictures->Request( file );

        const auto next{ ImGui::GetCursorScreenPos() };
        const auto shader{ isOpen ? mShader : mPictures->GetShader( file.mPath ) };
        const ImVec2 corner{ origin.x + inset, origin.y + inset };
        const ImVec2 end{ corner.x + size.x, corner.y + size.y };
        const auto rounding{ ImGui::GetStyle().FrameRounding };
        auto *draw{ ImGui::GetWindowDrawList() };

        if ( const auto picture{ mPictures->GetPicture( file.mPath ) } ) {
            DrawPreviewImage( draw, corner, end, picture, rounding );
        }
        else {
            const imgui::ImGuiScopedColor quiet{ ImGuiCol_Text, imgui::widget::GetQuietTextColor() };
            draw->AddRectFilled( corner, end, ImGui::GetColorU32( ImGuiCol_FrameBg ), rounding );
            imgui::widget::DrawCenteredIcon( GetKindIcon( file, shader ), corner, end );
        }

        if ( isOpen ) {
            draw->AddRect( corner, end, imgui::GetColorU32( ThemeColor::eAccent ), rounding, 0, kPickedLine );
        }

        // Two lines beside it, in the middle of its height.
        const bool hasFailed{ shader && shader->GetState() == UserShaderState::eFailed };
        const auto kind{ hasFailed ? GetErrorText( shader ) : GetKindText( file, shader ) };
        const auto lineHeight{ ImGui::GetTextLineHeightWithSpacing() + kRowGap };
        const ImVec2 text{ end.x + inset * 2.0f, corner.y + ( size.y - lineHeight - ImGui::GetTextLineHeight() ) * 0.5f };

        ImGui::SetCursorScreenPos( text );
        imgui::widget::StrongText( file.mName.c_str() );
        ImGui::SetCursorScreenPos( { text.x, text.y + lineHeight } );
        ImGui::PushStyleColor( ImGuiCol_Text, hasFailed ? imgui::GetColor( ThemeColor::eError ) : isOpen ? imgui::GetColor( ThemeColor::eAccent ) : imgui::widget::GetQuietTextColor() );
        imgui::widget::FittedText( kind.c_str() );
        ImGui::PopStyleColor();

        ImGui::SetCursorScreenPos( next );
        ImGui::Dummy( {} );
    }

    // A name, and the three kinds: picking one makes the file.
    auto ShaderPanel::DrawCreation() -> void {
        const auto unit{ ImGui::GetFontSize() };
        const auto inset{ kInset * unit };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ inset, inset } };
        ImGui::SetNextWindowSize( { kCreationWidth * unit, 0.0f } );

        if ( !ImGui::BeginPopup( kCreationPopup ) ) {
            return;
        }

        if ( ImGui::IsWindowAppearing() ) {
            ImGui::SetKeyboardFocusHere();
        }

        ImGui::SetNextItemWidth( -FLT_MIN );
        EditText( "##Name", mNewName );

        const bool isName{ !mNewName.empty() && mNewName.find_first_of( kForbiddenInNames ) == eastl::string::npos };
        const bool isTaken{ isName && ShaderFiles::GetNewPath( mNewName ).Exists() };

        if ( isTaken ) {
            const imgui::ImGuiScopedColor color{ ImGuiCol_Text, imgui::GetColor( ThemeColor::eWarning ) };
            ImGui::TextWrapped( "%s", MKT_LOC( "shader_new_taken" ).c_str() );
        }

        ImGui::BeginDisabled( !isName || isTaken );

        for ( const auto &kind: kNewShaders ) {
            const auto origin{ ImGui::GetCursorScreenPos() };
            const auto lines{ ImGui::GetTextLineHeight() * 2.0f + inset * 0.3f };
            const auto height{ lines + inset };

            if ( ImGui::Selectable( ( eastl::string{ "##" } + kind.mNameKey ).c_str(), false, ImGuiSelectableFlags_None, { 0.0f, height } ) ) {
                CreateShader( kind.mType );
            }

            const auto next{ ImGui::GetCursorScreenPos() };
            const auto iconWidth{ unit * 2.4f };

            {
                const imgui::ImGuiScopedColor accent{ ImGuiCol_Text, imgui::GetColor( ThemeColor::eAccent ) };
                imgui::widget::DrawCenteredIcon( kind.mIcon, origin, { origin.x + iconWidth, origin.y + height } );
            }

            ImGui::SetCursorScreenPos( { origin.x + iconWidth, origin.y + inset * 0.5f } );
            imgui::widget::StrongText( MKT_LOC( kind.mNameKey ).c_str() );
            ImGui::SetCursorScreenPos( { origin.x + iconWidth, origin.y + inset * 0.8f + ImGui::GetTextLineHeight() } );
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
            imgui::widget::FittedText( MKT_LOC( kind.mAboutKey ).c_str() );
            ImGui::PopStyleColor();

            ImGui::SetCursorScreenPos( next );
            ImGui::Dummy( {} );
        }

        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    // ---------------------------------------------------------------- The middle

    auto ShaderPanel::DrawMiddle( const f32 width, const f32 timeStep ) -> void {
        constexpr auto kFlags{ ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse };

        if ( !ImGui::BeginChild( "##Middle", { width, 0.0f }, ImGuiChildFlags_None, kFlags ) ) {
            ImGui::EndChild();
            return;
        }

        if ( mPath.IsEmpty() ) {
            const auto &text{ MKT_LOC( mFiles.GetFiles().empty() ? "shader_panel_no_files" : "shader_panel_choose" ) };
            const auto room{ ImGui::GetContentRegionAvail() };
            const auto size{ ImGui::CalcTextSize( text.c_str(), nullptr, false, room.x * 0.8f ) };
            ImGui::SetCursorPos( { ( room.x - size.x ) * 0.5f, ( room.y - size.y ) * 0.5f } );
            ImGui::PushTextWrapPos( ( room.x + size.x ) * 0.5f + 1.0f );
            ImGui::TextDisabled( "%s", text.c_str() );
            ImGui::PopTextWrapPos();
            ImGui::EndChild();
            return;
        }

        DrawTitle();

        const auto room{ ImGui::GetContentRegionAvail() };
        const auto problemsHeight{ GetProblemsHeight( room.x ) };

        if ( mView == View::ePicture ) {
            DrawPicture( { room.x, glm::max( room.y - problemsHeight, 1.0f ) }, timeStep );
        }
        else if ( mView == View::eBoth ) {
            if ( ImGui::BeginChild( "##Upper", { 0.0f, room.y * kPictureShare }, ImGuiChildFlags_ResizeY, kFlags ) ) {
                DrawPicture( ImGui::GetContentRegionAvail(), timeStep );
            }

            ImGui::EndChild();
        }

        if ( problemsHeight > 0.0f ) {
            DrawProblems( problemsHeight );
        }

        if ( mView != View::ePicture ) {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, GetSpacing() };
            mSource.Draw( "##Source", ImGui::GetContentRegionAvail() );
        }

        ImGui::EndChild();
    }

    auto ShaderPanel::DrawTitle() -> void {
        const auto unit{ ImGui::GetFontSize() };
        const auto inset{ kInset * unit };
        const auto row{ GetBarRowHeight() };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ inset, inset * 0.7f } };

        if ( ImGui::BeginChild( "##Title", { 0.0f, row + inset * 1.4f }, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) ) {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, GetSpacing() };
            const eastl::array<imgui::widget::Segment, static_cast<usize>( View::eCount )> views{ {
                { .mName = MKT_LOC( "shader_view_picture" ).c_str() },
                { .mName = MKT_LOC( "shader_view_both" ).c_str(), .mHelp = MKT_LOC( "shader_view_both_help" ).c_str() },
                { .mName = MKT_LOC( "shader_panel_source" ).c_str() },
            } };
            f32 viewsWidth{};

            // As SegmentedControl has it where there is room.
            for ( const auto &view: views ) {
                viewsWidth += ImGui::CalcTextSize( view.mName ).x + unit * 1.8f;
            }

            const auto start{ ImGui::GetCursorPos() };
            const auto end{ ImGui::GetContentRegionMax().x - viewsWidth };
            ImGui::SetCursorPosY( start.y + ( row - ImGui::GetTextLineHeight() ) * 0.5f );

            // The name and how it is doing, up to the views.
            if ( ImGui::BeginChild( "##Name", { glm::max( end - start.x - inset, 1.0f ), ImGui::GetTextLineHeight() }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar ) ) {
                const auto status{ GetStatus() };
                const auto dot{ kDotSize * unit };
                const eastl::string name{ mPath.GetStem() };

                const auto nameWidth{ ImGui::CalcTextSize( name.c_str() ).x };
                imgui::widget::StrongText( name.c_str() );
                imgui::widget::TooltipText( scripting::ProjectScripts::MakeRelative( mPath ) );
                ImGui::SameLine( nameWidth + inset * 1.5f );

                const auto place{ ImGui::GetCursorScreenPos() };
                ImGui::GetWindowDrawList()->AddCircleFilled( { place.x + dot * 0.5f, place.y + ImGui::GetTextLineHeight() * 0.5f }, dot * 0.5f, ImGui::GetColorU32( status.mDotColor ) );
                ImGui::SetCursorScreenPos( { place.x + dot * 2.0f, place.y } );
                ImGui::PushStyleColor( ImGuiCol_Text, status.mTextColor );
                imgui::widget::FittedText( status.mText.c_str() );
                ImGui::PopStyleColor();
            }

            ImGui::EndChild();
            ImGui::SetCursorPos( { glm::max( end, start.x ), start.y } );
            auto view{ static_cast<usize>( mView ) };

            if ( imgui::widget::SegmentedControl( "View", views, view ) ) {
                mView = static_cast<View>( view );
            }
        }

        ImGui::EndChild();
    }

    auto ShaderPanel::DrawPicture( const ImVec2 &size, const f32 timeStep ) -> void {
        const auto origin{ ImGui::GetCursorScreenPos() };
        const ImVec2 end{ origin.x + size.x, origin.y + size.y };
        const auto inset{ kInset * ImGui::GetFontSize() };
        const auto &reflection{ mShader->GetReflection() };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( origin, end, imgui::GetColorU32( ThemeColor::eViewportEmpty ) );

        if ( size.x < 1.0f || size.y < 1.0f ) {
            return;
        }

        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "##Picture", size );
        const auto after{ ImGui::GetCursorScreenPos() };

        if ( reflection.mEffects.empty() && reflection.mEntryPoints.empty() ) {
            DrawNote( { origin.x + inset, origin.y + inset }, MKT_LOC( mShader->IsCompiling() ? "shader_compiling" : "shader_preview_nothing" ) );
            return;
        }

        if ( !mPreview ) {
            mPreview = eastl::make_unique<ShaderPreview>( mDevice, *mState );
        }

        auto &settings{ mPreviewSettings };
        const auto &io{ ImGui::GetIO() };

        if ( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left, 0.0f ) ) {
            settings.mYaw -= io.MouseDelta.x * kOrbitSpeed;
            settings.mPitch = glm::clamp( settings.mPitch + io.MouseDelta.y * kOrbitSpeed, -kSteepestPitch, kSteepestPitch );
        }

        if ( ImGui::IsItemHovered() ) {
            settings.mDistance = glm::clamp( settings.mDistance - io.MouseWheel * kZoomSpeed, kDistances.x, kDistances.y );
        }

        // It always has the same shape, and is cut where the room has another.
        if ( const auto image{ mPreview->RenderShader( mShader, mValues, settings, mIsPaused ? 0.0f : timeStep, ShaderPreview::kSize ) } ) {
            DrawPreviewImage( draw, origin, end, image, 0.0f );
        }

        if ( mShader->GetState() == UserShaderState::eFailed ) {
            DrawNote( { origin.x + inset, origin.y + inset }, MKT_LOC( "shader_preview_last_version" ) );
        }
        else if ( !mPreview->GetProblem().empty() ) {
            DrawNote( { origin.x + inset, origin.y + inset }, mPreview->GetProblem() );
        }

        {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ kBarInset, kBarInset } };
            const auto top{ end.y - inset - GetBarHeight() };
            DrawTimeBar( { origin.x + inset, top } );

            if ( settings.mKind == ShaderPreviewKind::eDraw ) {
                // Above the other one where there isn't room beside it.
                const bool isNarrow{ mTimeBarWidth + mDrawingBarWidth + inset * 3.0f > size.x };
                DrawDrawingBar( { glm::max( end.x - inset - mDrawingBarWidth, origin.x + inset ), isNarrow ? top - GetBarHeight() - inset * 0.5f : top } );
            }
        }

        ImGui::SetCursorScreenPos( after );
        ImGui::Dummy( {} );
    }

    auto ShaderPanel::DrawNote( const ImVec2 &corner, const eastl::string &text ) const -> void {
        const auto padding{ imgui::widget::GetToolbarPadding() };
        const auto room{ glm::max( ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - corner.x * 2.0f + ImGui::GetWindowPos().x - padding.x * 2.0f, 1.0f ) };
        const auto size{ ImGui::CalcTextSize( text.c_str(), nullptr, false, room ) };
        auto *draw{ ImGui::GetWindowDrawList() };

        draw->AddRectFilled( corner, { corner.x + size.x + padding.x * 2.0f, corner.y + size.y + padding.y * 2.0f }, imgui::GetColorU32( ThemeColor::eOverlayBackground ), ImGui::GetStyle().FrameRounding );
        draw->AddText( ImGui::GetFont(), ImGui::GetFontSize(), { corner.x + padding.x, corner.y + padding.y }, ImGui::GetColorU32( ImGuiCol_Text ), text.c_str(), nullptr, room );
    }

    auto ShaderPanel::DrawTimeBar( const ImVec2 &corner ) -> void {
        const auto side{ GetBarRowHeight() };
        BeginBar( corner, mTimeBarWidth );
        ImGui::PushStyleColor( ImGuiCol_Button, ImVec4{} );

        if ( imgui::widget::ToggleIconButton( "##Pause", mIsPaused ? ICON_MD_PLAY_ARROW : ICON_MD_PAUSE, mIsPaused, { side, side } ) ) {
            mIsPaused = !mIsPaused;
        }

        imgui::widget::TooltipText( MKT_LOC( "shader_preview_pause" ) );
        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##Restart", ICON_MD_REPLAY, { side, side } ) ) {
            mPreview->Restart();
        }

        imgui::widget::TooltipText( MKT_LOC( "shader_preview_restart" ) );
        ImGui::PopStyleColor();
        ImGui::SameLine();

        // A fixed width, so that the bar doesn't change with the numbers.
        const auto time{ string::Format( "{:.1f} s", mPreview->GetTime() ) };
        const auto width{ kTimeWidth * ImGui::GetFontSize() };
        const auto start{ ImGui::GetCursorPosX() };
        ImGui::SetCursorPosX( start + glm::max( width - ImGui::CalcTextSize( time.c_str() ).x - kBarInset, 0.0f ) );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( time.c_str() );
        ImGui::SameLine( 0.0f, kBarInset );
        ImGui::Dummy( { 1.0f, side } );

        DrawShownChoice();
        mTimeBarWidth = EndBar();
    }

    // Everything the file can show, by name; nothing to choose where that is only one thing.
    auto ShaderPanel::DrawShownChoice() -> void {
        struct Choice {
            ShaderPreviewKind mKind{};
            eastl::string mName{};
        };

        const auto &reflection{ mShader->GetReflection() };
        eastl::vector<Choice> choices{};

        for ( const auto &effect: reflection.mEffects ) {
            choices.push_back( { ShaderPreviewKind::eEffect, effect.mStruct } );
        }

        if ( HasDrawing( reflection ) ) {
            choices.push_back( { ShaderPreviewKind::eDraw, MKT_LOC( "shader_preview_drawing" ) } );
        }

        for ( const auto &entry: reflection.mEntryPoints ) {
            if ( entry.mStage == ShaderEntryStage::eCompute ) {
                choices.push_back( { ShaderPreviewKind::eCompute, entry.mName } );
            }
        }

        if ( choices.size() < 2 ) {
            return;
        }

        const auto isShown{ [this]( const Choice &choice ) {
            return choice.mKind == mPreviewSettings.mKind && ( choice.mKind == ShaderPreviewKind::eDraw || choice.mName == ( choice.mKind == ShaderPreviewKind::eEffect ? mValues.mEffect : mPreviewSettings.mEntryPoint ) );
        } };
        const auto shown{ eastl::find_if( choices.begin(), choices.end(), isShown ) };

        ImGui::SameLine();
        ImGui::SetNextItemWidth( kShownWidth * ImGui::GetFontSize() );

        if ( !imgui::widget::BeginDropdown( "##Shown", shown != choices.end() ? shown->mName.c_str() : "" ) ) {
            return;
        }

        for ( const auto &choice: choices ) {
            if ( !ImGui::Selectable( choice.mName.c_str(), isShown( choice ) ) ) {
                continue;
            }

            mPreviewSettings.mKind = choice.mKind;

            if ( choice.mKind == ShaderPreviewKind::eEffect ) {
                mValues.mEffect = choice.mName;
            }
            else if ( choice.mKind == ShaderPreviewKind::eCompute ) {
                mPreviewSettings.mEntryPoint = choice.mName;
            }
        }

        ImGui::EndCombo();
    }

    // What the vertex shader gets: a sphere, or as many corners as a script would ask for.
    auto ShaderPanel::DrawDrawingBar( const ImVec2 &corner ) -> void {
        const eastl::array<imgui::widget::Segment, 2> shapes{ {
            { .mName = MKT_LOC( "shader_preview_no_mesh" ).c_str(), .mHelp = MKT_LOC( "shader_preview_no_mesh_help" ).c_str() },
            { .mName = MKT_LOC( "shader_preview_sphere" ).c_str(), .mHelp = MKT_LOC( "shader_preview_mesh_help" ).c_str() },
        } };
        const auto drawCount{ []( const cstr id, const cstr nameKey, i32 &count ) {
            ImGui::SameLine( 0.0f, kBarInset * 2.0f );
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( nameKey ).c_str() );
            ImGui::SameLine();
            ImGui::SetNextItemWidth( kCountWidth * ImGui::GetFontSize() );
            ImGui::DragInt( id, &count, 1.0f, 0, kMostVertices, "%d", ImGuiSliderFlags_AlwaysClamp );
        } };

        BeginBar( corner, mDrawingBarWidth );
        usize shape{ mPreviewSettings.mDrawsMesh ? 1u : 0u };

        if ( imgui::widget::SegmentedControl( "Shape", shapes, shape ) ) {
            mPreviewSettings.mDrawsMesh = shape == 1;
        }

        if ( !mPreviewSettings.mDrawsMesh ) {
            drawCount( "##Vertices", "shader_preview_vertices", mPreviewSettings.mVertices );
        }

        drawCount( "##Copies", "shader_preview_instances", mPreviewSettings.mInstances );
        mDrawingBarWidth = EndBar();
    }

    // A line for each, or what the compiler says where it names no line. Only so much of a long list shows at once.
    auto ShaderPanel::GetProblemsHeight( const f32 width ) const -> f32 {
        const auto &error{ mShader->GetError() };

        if ( error.empty() ) {
            return 0.0f;
        }

        const auto unit{ ImGui::GetFontSize() };
        const auto inset{ kInset * unit };
        const auto side{ ImGui::GetFrameHeight() };
        const auto count{ static_cast<f32>( mProblems.size() ) };
        const auto rows{ mProblems.empty() ? ImGui::CalcTextSize( error.c_str(), nullptr, false, glm::max( width - inset * 2.0f - side - GetSpacing().x, 1.0f ) ).y :
                                             count * side + ( count - 1.0f ) * GetSpacing().y };

        return glm::ceil( glm::min( glm::max( rows, side ) + inset * 1.4f, kProblemsHeight * unit ) );
    }

    auto ShaderPanel::DrawProblems( const f32 height ) -> void {
        const auto &error{ mShader->GetError() };
        const auto unit{ ImGui::GetFontSize() };
        const auto inset{ kInset * unit };
        const bool isCut{ height >= glm::floor( kProblemsHeight * unit ) };
        auto shade{ imgui::GetColor( ThemeColor::eError ) };
        shade.w = kProblemsShade;

        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ inset, inset * 0.7f } };
        ImGui::PushStyleColor( ImGuiCol_ChildBg, shade );
        const bool isVisible{ ImGui::BeginChild( "##Problems", { 0.0f, height }, ImGuiChildFlags_AlwaysUseWindowPadding, isCut ? ImGuiWindowFlags_None : ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) };
        ImGui::PopStyleColor();

        if ( isVisible ) {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, GetSpacing() };
            const auto &copy{ MKT_LOC( "compiler_status_copy_diagnostics" ) };
            const auto side{ ImGui::GetFrameHeight() };
            const auto textWidth{ ImGui::GetContentRegionAvail().x - side - GetSpacing().x };
            const auto start{ ImGui::GetCursorPos() };

            ImGui::SetCursorPosX( start.x + textWidth + GetSpacing().x );

            if ( imgui::widget::IconButton( "##Copy", ICON_MD_CONTENT_COPY, { side, side } ) ) {
                ImGui::SetClipboardText( error.c_str() );
            }

            imgui::widget::TooltipText( copy );
            ImGui::SetCursorPos( start );

            // What the compiler says where it names no line.
            if ( mProblems.empty() ) {
                ImGui::PushTextWrapPos( start.x + textWidth );
                ImGui::TextUnformatted( error.c_str() );
                ImGui::PopTextWrapPos();
            }

            for ( usize index{}; index < mProblems.size(); ++index ) {
                const auto &problem{ mProblems[index] };
                const filesystem::Path file{ problem.mFile.c_str() };
                const auto line{ string::Format( fmt::runtime( MKT_LOC( "shader_error_line" ).c_str() ), problem.mLine + 1 ) };
                const auto place{ file.GetAbsolute() == mPath.GetAbsolute() ? line : string::Format( "{}, {}", eastl::string{ file.GetFilename() }.c_str(), line.c_str() ) };

                ImGui::PushID( static_cast<int>( index ) );
                const auto origin{ ImGui::GetCursorPos() };

                if ( ImGui::Selectable( "##Problem", false, ImGuiSelectableFlags_None, { textWidth, side } ) ) {
                    ShowProblem( problem );
                }

                imgui::SetCursorHandOnLastItemHovered();
                imgui::widget::TooltipText( problem.mMessage );
                const auto next{ ImGui::GetCursorPos() };
                ImGui::SetCursorPos( { origin.x, origin.y + ( side - ImGui::GetTextLineHeight() ) * 0.5f } );

                if ( ImGui::BeginChild( "##Text", { textWidth, ImGui::GetTextLineHeight() }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoInputs ) ) {
                    imgui::widget::FittedText( string::Format( "{} {}: {}", ICON_MD_ERROR, place.c_str(), problem.mMessage.c_str() ).c_str() );
                }

                ImGui::EndChild();
                ImGui::SetCursorPos( next );
                ImGui::PopID();
            }

            ImGui::Dummy( {} );
        }

        ImGui::EndChild();
    }

    // ---------------------------------------------------------------- The side

    auto ShaderPanel::DrawSide( const f32 height ) -> void {
        const auto inset{ kInset * ImGui::GetFontSize() };
        // ImGui wants some room under the buttons.
        const auto actions{ glm::ceil( ImGui::GetFrameHeight() + kActionExtraHeight + inset * 2.0f + kBarInset ) };

        if ( ImGui::BeginChild( "##Side", { 0.0f, height }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) ) {
            {
                const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ inset, inset } };

                if ( ImGui::BeginChild( "##Page", { 0.0f, glm::max( ImGui::GetContentRegionAvail().y - actions, 1.0f ) }, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
                    const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, GetSpacing() };
                    DrawParameters();
                    DrawFunctions();
                }

                ImGui::EndChild();
            }

            if ( imgui::widget::BeginStrip( "##Actions", { 0.0f, 0.0f }, { inset, inset } ) ) {
                const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, GetSpacing() };
                DrawActions();
            }

            ImGui::EndChild();
        }

        ImGui::EndChild();
    }

    auto ShaderPanel::DrawParameters() -> void {
        const auto &reflection{ mShader->GetReflection() };
        bool isEmpty{ true };

        if ( !reflection.mParameters.mParameters.empty() ) {
            isEmpty = false;

            if ( imgui::widget::Header( "Parameters", MKT_LOC( "shader_panel_parameters" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                ( void )DrawShaderParameterPage( reflection.mParameters, mValues );
            }
        }

        for ( const auto &effect: reflection.mEffects ) {
            if ( effect.mParameters.empty() ) {
                continue;
            }

            isEmpty = false;
            ImGui::PushID( effect.mStruct.c_str() );

            if ( imgui::widget::Header( "Effect", string::Format( fmt::runtime( MKT_LOC( "shader_parameters_of" ).c_str() ), effect.mStruct.c_str() ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                // Two effects can have a parameter of the same name: only the one that is shown is edited.
                ImGui::BeginDisabled( effect.mStruct != mValues.mEffect );
                ( void )DrawShaderParameterPage( effect, mValues );
                ImGui::EndDisabled();
            }

            ImGui::PopID();
        }

        if ( !isEmpty ) {
            ImGui::Spacing();
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
            ImGui::TextWrapped( "%s", MKT_LOC( reflection.mEffects.empty() ? "shader_panel_values_help" : "shader_panel_effect_values_help" ).c_str() );
            ImGui::PopStyleColor();
            ImGui::Spacing();
        }
    }

    auto ShaderPanel::DrawFunctions() -> void {
        const auto &reflection{ mShader->GetReflection() };

        if ( reflection.mEntryPoints.empty() && reflection.mEffects.empty() ) {
            return;
        }

        if ( !imgui::widget::Header( "Functions", MKT_LOC( "shader_panel_functions" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        const auto drawRow{ [this]( const cstr icon, const eastl::string &name, const eastl::string &stage ) {
            const auto height{ ImGui::GetFrameHeight() };
            const auto origin{ ImGui::GetCursorScreenPos() };
            const auto end{ ImGui::GetContentRegionAvail().x };
            const auto textTop{ origin.y + ( height - ImGui::GetTextLineHeight() ) * 0.5f };

            if ( ImGui::Selectable( ( "##" + name ).c_str(), false, ImGuiSelectableFlags_None, { 0.0f, height } ) ) {
                ShowFunction( name );
            }

            imgui::SetCursorHandOnLastItemHovered();
            imgui::widget::TooltipText( MKT_LOC( "shader_function_help" ) );
            auto *draw{ ImGui::GetWindowDrawList() };

            {
                const imgui::ImGuiScopedColor accent{ ImGuiCol_Text, imgui::GetColor( ThemeColor::eAccent ) };
                imgui::widget::DrawCenteredIcon( icon, origin, { origin.x + height, origin.y + height } );
            }

            draw->AddText( { origin.x + height + ImGui::GetStyle().ItemInnerSpacing.x, textTop }, ImGui::GetColorU32( ImGuiCol_Text ), name.c_str() );
            draw->AddText( { origin.x + end - ImGui::CalcTextSize( stage.c_str() ).x, textTop }, ImGui::GetColorU32( imgui::widget::GetQuietTextColor() ), stage.c_str() );
        } };

        for ( const auto &entry: reflection.mEntryPoints ) {
            const auto stage{ GetStageName( entry.mStage ) };
            drawRow( GetStageIcon( entry.mStage ), entry.mName, entry.mStage == ShaderEntryStage::eCompute ?
                string::Format( "{}, {} x {} x {}", stage.c_str(), entry.mGroupSize.x, entry.mGroupSize.y, entry.mGroupSize.z ) : stage );
        }

        for ( const auto &effect: reflection.mEffects ) {
            drawRow( ICON_MD_IMAGE, effect.mStruct, MKT_LOC( "shader_template_effect" ) );
        }
    }

    auto ShaderPanel::DrawActions() -> void {
        const auto height{ ImGui::GetFrameHeight() + kActionExtraHeight };
        const ImVec2 square{ height * 1.2f, height };
        const auto &edit{ MKT_LOC( "shader_panel_edit" ) };

        if ( imgui::widget::IconLabelButton( "##Edit", ICON_MD_EDIT, edit, false, { ImGui::GetContentRegionAvail().x - ( square.x + GetSpacing().x ) * 2.0f, height } ) ) {
            mState->mOpen.mScript.Request( mPath );
        }

        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##External", ICON_MD_OPEN_IN_NEW, square ) ) {
            ( void )filesystem::OpenInTextEditor( mPath, mState->mExternalEditor );
        }

        imgui::widget::TooltipText( MKT_LOC( "script_editor_open_externally" ) );
        ImGui::SameLine();
        ImGui::BeginDisabled( mShader->IsCompiling() );

        if ( imgui::widget::IconButton( "##Compile", ICON_MD_REFRESH, square ) ) {
            mShader->Rebuild();
        }

        ImGui::EndDisabled();
        imgui::widget::TooltipText( MKT_LOC( "shader_panel_compile" ) );
    }
}// namespace mikoto::editor
