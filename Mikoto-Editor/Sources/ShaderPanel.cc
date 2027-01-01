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


#include <exception>
#include <filesystem>
#include <system_error>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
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
    using graphics::UserShaderState;
    using shaders::ShaderEntryStage;

    static constexpr ImVec2 kPanelSize{ 1100.0f, 680.0f };
    static constexpr f32 kFilesWidth{ 230.0f };
    static constexpr f32 kDetailsShare{ 0.45f };
    static constexpr f32 kErrorsHeight{ 120.0f };

    static constexpr f64 kSearchSeconds{ 3.0 };

    static constexpr f32 kOrbitSpeed{ 0.35f };
    static constexpr f32 kZoomSpeed{ 0.4f };
    static constexpr f32 kSteepestPitch{ 85.0f };
    static constexpr float2 kDistances{ 1.5f, 30.0f };

    // No preview needs more pixels than this on a side.
    static constexpr f32 kLargestPreview{ 1536.0f };
    static constexpr int kMostVertices{ 1'000'000 };

    ShaderPanel::ShaderPanel( const ShaderPanelCreateInfo &info )
        : Panel{ "Shaders", "Shaders", info.mGroup, info.mIsToggleable },
          mState{ info.mState },
          mDevice{ info.mDevice } {
        mPanelIsVisible = false;

        mSource.SetLanguage( imgui::TextLanguage::eHlsl );
        mSource.SetReadOnly( true );
    }

    auto ShaderPanel::FindFiles() -> void {
        const auto now{ ImGui::GetTime() };

        if ( now - mLastSearch < kSearchSeconds ) {
            return;
        }

        mLastSearch = now;
        mFiles.clear();

        const auto &assets{ scripting::ProjectScripts::GetAssetsDirectory() };

        if ( assets.IsEmpty() ) {
            return;
        }

        constexpr auto kOptions{ std::filesystem::directory_options::skip_permission_denied };
        std::error_code error{};

        for ( std::filesystem::recursive_directory_iterator entry{ assets.GetPathTyped<std::filesystem::path>(), kOptions, error }, end{}; !error && entry != end; entry.increment( error ) ) {
            std::error_code ignored{};

            if ( const filesystem::Path path{ entry->path() }; IsShaderFile( path ) && entry->is_regular_file( ignored ) ) {
                mFiles.push_back( path );
            }
        }

        eastl::sort( mFiles.begin(), mFiles.end(), []( const filesystem::Path &left, const filesystem::Path &right ) {
            return left.GetFilename() < right.GetFilename();
        } );
    }

    auto ShaderPanel::Open( const filesystem::Path &path ) -> void {
        mPath = path;
        mShader = graphics::RenderSystem::Get().GetUserShaders()->Load( path );
        mRevision = 0;
        mError.clear();
        mSource.ClearMarkers();

        mValues = {};
        mPreviewSettings = {};

        if ( mPreview ) {
            mPreview->Restart();
        }
    }

    auto ShaderPanel::RefreshShader() -> void {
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
            mSource.ClearMarkers();

            for ( const auto &problem: FindShaderProblems( mError ) ) {
                if ( filesystem::Path{ problem.mFile.c_str() }.GetAbsolute() == mPath.GetAbsolute() ) {
                    mSource.AddMarker( problem.mLine, imgui::GetColor( imgui::ThemeColor::eError ), problem.mMessage );
                }
            }
        }

        if ( mRevision == mShader->GetRevision() ) {
            return;
        }

        mRevision = mShader->GetRevision();

        const auto &reflection{ mShader->GetReflection() };
        const bool draws{ reflection.FindEntryPoint( ShaderEntryStage::eVertex ) && reflection.FindEntryPoint( ShaderEntryStage::ePixel ) };
        const auto *compute{ reflection.FindEntryPoint( ShaderEntryStage::eCompute ) };

        // What was chosen stays, as long as the shader still has it.
        const auto *chosen{ reflection.FindEntryPoint( mPreviewSettings.mEntryPoint ) };

        if ( compute && ( !chosen || chosen->mStage != ShaderEntryStage::eCompute ) ) {
            mPreviewSettings.mEntryPoint = compute->mName;
        }

        const auto shows{ [&]( const ShaderPreviewKind kind ) {
            return kind == ShaderPreviewKind::eEffect ? !reflection.mEffects.empty() : kind == ShaderPreviewKind::eDraw ? draws : compute != nullptr;
        } };

        for ( const auto kind: { mPreviewSettings.mKind, ShaderPreviewKind::eEffect, ShaderPreviewKind::eDraw, ShaderPreviewKind::eCompute } ) {
            if ( shows( kind ) ) {
                mPreviewSettings.mKind = kind;
                break;
            }
        }

        mValues.mShader = mPath;

        if ( !reflection.FindEffect( mValues.mEffect ) ) {
            mValues.mEffect = reflection.mEffects.empty() ? eastl::string{} : reflection.mEffects.front().mStruct;
        }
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

        if ( !mPanelIsVisible ) {
            // Its world and its renderer cost memory.
            mPreview.reset();
            return;
        }

        MKT_BEGIN_PROFILER_NAMED();
        ImGui::SetNextWindowSize( kPanelSize, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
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

        FindFiles();

        if ( ImGui::BeginChild( "##Files", { kFilesWidth, 0.0f }, ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX ) ) {
            DrawFiles();
        }

        ImGui::EndChild();
        ImGui::SameLine();

        if ( ImGui::BeginChild( "##Shader" ) ) {
            DrawShader( timeStep );
        }

        ImGui::EndChild();
        ImGui::End();
    }

    auto ShaderPanel::DrawFiles() -> void {
        mFilter.Draw( "##Filter", -1.0f );

        if ( mFiles.empty() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "shader_panel_no_files" ).c_str() );
        }

        for ( const auto &path: mFiles ) {
            if ( mFilter.PassFilter( path.GetC_Str() ) ) {
                DrawFile( path );
            }
        }
    }

    auto ShaderPanel::DrawFile( const filesystem::Path &path ) -> void {
        const auto known{ graphics::RenderSystem::Get().GetUserShaders()->GetShaders() };
        const auto shader{ eastl::find_if( known.begin(), known.end(), [&path]( const graphics::UserShaderHandle &candidate ) {
            return candidate->GetPath() == path;
        } ) };
        const bool hasFailed{ shader != known.end() && ( *shader )->GetState() == UserShaderState::eFailed };

        const imgui::ImGuiScopedColor color{ ImGuiCol_Text, hasFailed ? imgui::GetColor( imgui::ThemeColor::eError ) : ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
        const auto label{ string::Format( "{} {}##{}", hasFailed ? ICON_MD_ERROR : ICON_MD_CODE, eastl::string{ path.GetFilename() }.c_str(), path.GetC_Str() ) };

        if ( ImGui::Selectable( label.c_str(), path == mPath ) ) {
            Open( path );
        }

        imgui::widget::ItemTooltip( "%s", scripting::ProjectScripts::MakeRelative( path ).c_str() );
    }

    auto ShaderPanel::DrawShader( const f32 timeStep ) -> void {
        if ( mPath.IsEmpty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "shader_panel_choose" ).c_str() );
            return;
        }

        RefreshShader();
        DrawTitle();
        DrawErrors();

        const auto space{ ImGui::GetContentRegionAvail() };

        if ( ImGui::BeginChild( "##Details", { space.x * kDetailsShare, 0.0f }, ImGuiChildFlags_ResizeX ) ) {
            const eastl::array views{ MKT_LOC( "shader_panel_declares" ).c_str(), MKT_LOC( "shader_panel_source" ).c_str() };

            if ( imgui::widget::TabStrip( "Views", views ) == 0 ) {
                DrawDeclarations();
            }
            else {
                DrawSource();
            }
        }

        ImGui::EndChild();
        ImGui::SameLine();

        if ( ImGui::BeginChild( "##Preview" ) ) {
            DrawPreview( timeStep );
        }

        ImGui::EndChild();
    }

    auto ShaderPanel::DrawTitle() -> void {
        const auto height{ ImGui::GetFrameHeight() };
        const auto drawButton{ [height]( const core::cstr id, const core::cstr icon, const core::cstr textKey ) {
            const auto &text{ MKT_LOC( textKey ) };
            const bool pressed{ imgui::widget::IconLabelButton( id, icon, text, false, { imgui::widget::IconLabelButtonWidth( icon, text ), height } ) };
            ImGui::SameLine();
            return pressed;
        } };

        if ( drawButton( "##Edit", ICON_MD_EDIT, "shader_panel_edit" ) ) {
            mState->mOpen.mScript.Request( mPath );
        }

        if ( drawButton( "##External", ICON_MD_OPEN_IN_NEW, "script_editor_open_externally" ) ) {
            ( void )filesystem::OpenInTextEditor( mPath, mState->mExternalEditor );
        }

        ImGui::BeginDisabled( mShader->IsCompiling() );

        if ( drawButton( "##Compile", ICON_MD_REFRESH, "shader_panel_compile" ) ) {
            mShader->Rebuild();
        }

        ImGui::EndDisabled();
        ImGui::AlignTextToFramePadding();

        const bool hasFailed{ mShader->GetState() == UserShaderState::eFailed };
        const auto state{ mShader->IsCompiling() ? "shader_compiling" : hasFailed ? "shader_has_errors" : "shader_panel_compiled" };
        const imgui::ImGuiScopedColor color{ ImGuiCol_Text, hasFailed ? imgui::GetColor( imgui::ThemeColor::eError ) : ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) };
        ImGui::TextUnformatted( MKT_LOC( state ).c_str() );
    }

    auto ShaderPanel::DrawErrors() -> void {
        const auto &error{ mShader->GetError() };

        if ( error.empty() ) {
            return;
        }

        if ( ImGui::BeginChild( "##Errors", { 0.0f, kErrorsHeight }, ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeY, ImGuiWindowFlags_HorizontalScrollbar ) ) {
            const imgui::ImGuiScopedColor color{ ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eError ) };
            ImGui::TextUnformatted( error.c_str() );

            if ( ImGui::BeginPopupContextWindow() ) {
                if ( ImGui::MenuItem( MKT_LOC( "compiler_status_copy_diagnostics" ).c_str() ) ) {
                    ImGui::SetClipboardText( error.c_str() );
                }

                ImGui::EndPopup();
            }
        }

        ImGui::EndChild();
    }

    static auto GetStageName( const ShaderEntryStage stage ) -> eastl::string {
        switch ( stage ) {
            case ShaderEntryStage::eCompute: return MKT_LOC( "shader_stage_compute" );
            case ShaderEntryStage::eVertex: return MKT_LOC( "shader_stage_vertex" );
            case ShaderEntryStage::ePixel: return MKT_LOC( "shader_stage_pixel" );
            default: return MKT_LOC( "shader_stage_other" );
        }
    }

    auto ShaderPanel::DrawDeclarations() -> void {
        const auto &reflection{ mShader->GetReflection() };

        if ( !reflection.mEntryPoints.empty() ) {
            ImGui::SeparatorText( MKT_LOC( "shader_panel_functions" ).c_str() );

            if ( BeginPropertyTable( "##EntryPoints" ) ) {
                for ( const auto &entry: reflection.mEntryPoints ) {
                    NextProperty( entry.mName );
                    ImGui::AlignTextToFramePadding();

                    if ( entry.mStage == ShaderEntryStage::eCompute ) {
                        ImGui::Text( "%s ( %u × %u × %u )", GetStageName( entry.mStage ).c_str(), entry.mGroupSize.x, entry.mGroupSize.y, entry.mGroupSize.z );
                    }
                    else {
                        ImGui::TextUnformatted( GetStageName( entry.mStage ).c_str() );
                    }
                }

                ImGui::EndTable();
            }
        }

        if ( !reflection.mParameters.mParameters.empty() ) {
            ImGui::SeparatorText( MKT_LOC( "shader_panel_parameters" ).c_str() );
            ImGui::PushID( "Parameters" );
            ( void )DrawShaderParameters( reflection.mParameters, mValues );
            ImGui::PopID();
        }

        for ( const auto &effect: reflection.mEffects ) {
            ImGui::SeparatorText( string::Format( "{}: {}", MKT_LOC( "shader_effect" ).c_str(), effect.mStruct.c_str() ).c_str() );
            ImGui::PushID( effect.mStruct.c_str() );

            // Two effects can have a parameter of the same name: only the one that is shown is edited.
            ImGui::BeginDisabled( effect.mStruct != mValues.mEffect );
            ( void )DrawShaderParameters( effect, mValues );
            ImGui::EndDisabled();
            ImGui::PopID();
        }

        ImGui::Spacing();
        ImGui::TextDisabled( "%s", MKT_LOC( "shader_panel_values_help" ).c_str() );
    }

    auto ShaderPanel::DrawSource() -> void {
        mSource.Draw( "##Source", ImGui::GetContentRegionAvail() );
    }

    auto ShaderPanel::DrawPreviewSettings() -> void {
        const auto &reflection{ mShader->GetReflection() };
        const bool draws{ reflection.FindEntryPoint( ShaderEntryStage::eVertex ) && reflection.FindEntryPoint( ShaderEntryStage::ePixel ) };
        const auto height{ ImGui::GetFrameHeight() };

        if ( imgui::widget::ToggleIconButton( "##Pause", mIsPaused ? ICON_MD_PLAY_ARROW : ICON_MD_PAUSE, mIsPaused, { height, height } ) ) {
            mIsPaused = !mIsPaused;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "shader_preview_pause" ).c_str() );
        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##Restart", ICON_MD_REPLAY, { height, height } ) ) {
            mPreview->Restart();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "shader_preview_restart" ).c_str() );
        ImGui::SameLine();

        // Everything the file can show, by name.
        const auto shown{ mPreviewSettings.mKind == ShaderPreviewKind::eEffect ? mValues.mEffect
                          : mPreviewSettings.mKind == ShaderPreviewKind::eDraw  ? MKT_LOC( "shader_preview_drawing" )
                                                                               : mPreviewSettings.mEntryPoint };
        ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x );

        if ( ImGui::BeginCombo( "##Shown", shown.c_str() ) ) {
            for ( const auto &effect: reflection.mEffects ) {
                if ( ImGui::Selectable( effect.mStruct.c_str(), mPreviewSettings.mKind == ShaderPreviewKind::eEffect && effect.mStruct == mValues.mEffect ) ) {
                    mPreviewSettings.mKind = ShaderPreviewKind::eEffect;
                    mValues.mEffect = effect.mStruct;
                }
            }

            if ( draws && ImGui::Selectable( MKT_LOC( "shader_preview_drawing" ).c_str(), mPreviewSettings.mKind == ShaderPreviewKind::eDraw ) ) {
                mPreviewSettings.mKind = ShaderPreviewKind::eDraw;
            }

            for ( const auto &entry: reflection.mEntryPoints ) {
                if ( entry.mStage == ShaderEntryStage::eCompute &&
                     ImGui::Selectable( entry.mName.c_str(), mPreviewSettings.mKind == ShaderPreviewKind::eCompute && entry.mName == mPreviewSettings.mEntryPoint ) ) {
                    mPreviewSettings.mKind = ShaderPreviewKind::eCompute;
                    mPreviewSettings.mEntryPoint = entry.mName;
                }
            }

            ImGui::EndCombo();
        }

        if ( mPreviewSettings.mKind == ShaderPreviewKind::eDraw && BeginPropertyTable( "##Drawing" ) ) {
            ( void )DrawSwitchRow( "shader_preview_mesh", mPreviewSettings.mDrawsMesh, "shader_preview_mesh_help" );

            if ( !mPreviewSettings.mDrawsMesh ) {
                NextProperty( MKT_LOC( "shader_preview_vertices" ) );
                ImGui::DragInt( "##Vertices", &mPreviewSettings.mVertices, 1.0f, 0, kMostVertices, "%d", ImGuiSliderFlags_AlwaysClamp );
            }

            NextProperty( MKT_LOC( "shader_preview_instances" ) );
            ImGui::DragInt( "##Instances", &mPreviewSettings.mInstances, 1.0f, 0, kMostVertices, "%d", ImGuiSliderFlags_AlwaysClamp );
            ImGui::EndTable();
        }
    }

    auto ShaderPanel::DrawPreview( const f32 timeStep ) -> void {
        const auto &reflection{ mShader->GetReflection() };
        const bool hasSomething{ !reflection.mEffects.empty() || !reflection.mEntryPoints.empty() };

        if ( !hasSomething ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "shader_preview_nothing" ).c_str() );
            return;
        }

        if ( !mPreview ) {
            mPreview = eastl::make_unique<ShaderPreview>( mDevice, *mState );
        }

        DrawPreviewSettings();

        // The line for a problem keeps its place, so the picture doesn't jump.
        const auto space{ ImGui::GetContentRegionAvail() };
        const ImVec2 area{ space.x, space.y - ImGui::GetTextLineHeightWithSpacing() };

        if ( area.x < 1.0f || area.y < 1.0f ) {
            return;
        }

        const auto origin{ ImGui::GetCursorScreenPos() };
        ImGui::InvisibleButton( "##Picture", area );

        auto &settings{ mPreviewSettings };
        const auto &io{ ImGui::GetIO() };

        if ( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left, 0.0f ) ) {
            settings.mYaw -= io.MouseDelta.x * kOrbitSpeed;
            settings.mPitch = glm::clamp( settings.mPitch + io.MouseDelta.y * kOrbitSpeed, -kSteepestPitch, kSteepestPitch );
        }

        if ( ImGui::IsItemHovered() ) {
            settings.mDistance = glm::clamp( settings.mDistance - io.MouseWheel * kZoomSpeed, kDistances.x, kDistances.y );
        }

        const f32 scale{ glm::min( 1.0f, kLargestPreview / glm::max( area.x, area.y ) ) };
        const uint2 size{ glm::max( float2{ area.x, area.y } * scale, float2{ 1.0f } ) };

        if ( const auto image{ mPreview->RenderShader( mShader, mValues, settings, mIsPaused ? 0.0f : timeStep, size ) } ) {
            ImGui::GetWindowDrawList()->AddImage( imgui::ImGuiService::Get()->GetTextureID( image ), origin, { origin.x + area.x, origin.y + area.y } );
        }

        ImGui::TextDisabled( "%s", mPreview->GetProblem().c_str() );
    }
}// namespace mikoto::editor
