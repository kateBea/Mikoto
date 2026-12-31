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

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Filesystem/FileSystem.hh>

#include <Application/MaterialFunctionFile.hh>
#include <Application/EditorState.hh>

#include <Core/Exception.hh>
#include <Core/YamlParser.hh>
#include <Text/LocalizationService.hh>

#include <Panels/MaterialFunctionPanel.hh>

namespace mikoto::editor {
    using namespace material::graph;

    static constexpr core::f32 kInterfaceColumnWeight{ 0.28f };
    static constexpr core::f32 kGraphColumnWeight{ 1.0f - kInterfaceColumnWeight };
    static constexpr core::f32 kCodeColumnWeight{ 0.4f };
    static constexpr core::cstr kUntitledFunctionName{ "MaterialFunction" };
    static constexpr core::cstr kDiscardPopup{ "Discard function changes" };
    static constexpr core::cstr kFileFilterName{ "Material function" };

    MaterialFunctionPanel::MaterialFunctionPanel( const MaterialFunctionPanelCreateInfo &info )
        : Panel{ "Material Function", "Material Function", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
        mFunction.SetDocument( MaterialDocument::CreateFunction() );

        // A call inside a function opens the called function here, behind the discard prompt.
        mGraph.SetFunctionOpener( [state = mState]( const filesystem::Path &path ) {
            if ( state ) {
                state->mOpen.mMaterialFunction.Request( path );
            }
        } );
        Check();
    }

    auto MaterialFunctionPanel::OnRender( core::f32 ) -> void {
        if ( const auto requested{ mState ? mState->mOpen.mMaterialFunction.Take() : eastl::nullopt } ) {
            mPanelIsVisible = true;
            RequestOpen( *requested );
        }

        if ( !mPanelIsVisible ) {
            return;
        }

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );

        const auto capture = [this]() -> eastl::optional<UndoState> { return CaptureUndoState(); };
        mUndoGesture.Begin( mState->mUndo, capture );

        DrawToolbar();
        DrawDiscardPrompt();

        if ( ImGui::BeginTable( "Function workspace", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp ) ) {
            ImGui::TableSetupColumn( "Interface", ImGuiTableColumnFlags_WidthStretch, kInterfaceColumnWeight );
            ImGui::TableSetupColumn( "Graph", ImGuiTableColumnFlags_WidthStretch, kGraphColumnWeight );
            ImGui::TableNextRow();

            ImGui::TableSetColumnIndex( 0 );

            if ( ImGui::BeginChild( "Interface" ) ) {
                if ( mGraph.DrawInterface( mFunction ) ) {
                    mUnsaved = true;
                    Check();
                }

                if ( !mMessage.empty() ) {
                    ImGui::Separator();
                    ImGui::TextWrapped( "%s", mMessage.c_str() );
                }
            }

            ImGui::EndChild();

            ImGui::TableSetColumnIndex( 1 );

            // The generated code opens beside the canvas, as in the material editor.
            if ( mGraph.IsCodeVisible() && ImGui::BeginTable( "Graph and code", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp ) ) {
                ImGui::TableSetupColumn( "Graph", ImGuiTableColumnFlags_WidthStretch, 1.0f - kCodeColumnWeight );
                ImGui::TableSetupColumn( "Code", ImGuiTableColumnFlags_WidthStretch, kCodeColumnWeight );
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );

                if ( ImGui::BeginChild( "Graph canvas", {}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar ) ) {
                    DrawGraph();
                }

                ImGui::EndChild();
                ImGui::TableSetColumnIndex( 1 );

                if ( ImGui::BeginChild( "Generated code", {}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar ) ) {
                    mGraph.DrawCode( mFunction, mPath.IsEmpty() ? eastl::string_view{ kUntitledFunctionName } : mPath.GetStem() );
                }

                ImGui::EndChild();
                ImGui::EndTable();
            }
            else {
                DrawGraph();
            }

            ImGui::EndTable();
        }

        mUndoGesture.End( mState->mUndo, capture, [this]( UndoState before, UndoState after ) {
            const UndoDocument document{ .mKind = UndoDocumentKind::eAsset, .mName = after.mPath.IsEmpty() ? eastl::string{ "Material function" } : eastl::string{ after.mPath.GetPath() } };
            const auto memory{ before.mText.size() + after.mText.size() };

            mState->mUndo.Push( *mState, MKT_LOC( "undo_edit_material_function" ),
                eastl::make_unique<UndoSnapshotCommand<UndoState>>( document, eastl::move( before ), eastl::move( after ),
                    [this]( EditorState &, const UndoState &state ) { ApplyUndoState( state ); }, memory ) );
        } );

        ImGui::End();
    }

    auto MaterialFunctionPanel::CaptureUndoState() const -> UndoState {
        const auto text{ core::YamlParser::Write( mFunction.Serialize() ) };
        return { .mPath = mPath, .mText = eastl::string{ text.data(), text.size() } };
    }

    auto MaterialFunctionPanel::ApplyUndoState( const UndoState &state ) -> void {
        // The panel holds one function: another file's unsaved changes are never discarded.
        if ( state.mPath.GetPath() != mPath.GetPath() && mUnsaved ) {
            MKT_THROW_RUNTIME_ERROR( "The Material Function editor has unsaved changes to another file." );
        }

        mFunction.Deserialize( core::YamlParser::Parse( state.mText.c_str() ) );
        mGraph.Reset();
        mPath = state.mPath;
        mUnsaved = true;
        mPanelIsVisible = true;
        Check();
    }

    auto MaterialFunctionPanel::DrawToolbar() -> void {
        if ( ImGui::Button( "New" ) ) {
            RequestOpen( {} );
        }

        ImGui::SameLine();

        if ( ImGui::Button( "Open..." ) ) {
            const auto extension{ eastl::string{ filesystem::kMikotoMaterialFunctionExtension } };

            if ( const auto chosen{ filesystem::OpenFileDialog( { { kFileFilterName, extension.c_str() } } ) }; !chosen.IsEmpty() ) {
                RequestOpen( chosen );
            }
        }

        ImGui::SameLine();

        if ( ImGui::Button( "Save" ) ) {
            Save( false );
        }

        ImGui::SameLine();

        if ( ImGui::Button( "Save as..." ) ) {
            Save( true );
        }

        ImGui::SameLine();
        mUnsaved |= mGraph.DrawToolbar( mFunction );

        ImGui::SameLine();
        const eastl::string name{ mPath.IsEmpty() ? eastl::string_view{ "Untitled function" } : mPath.GetFilename() };
        ImGui::TextDisabled( "%s%s", name.c_str(), mUnsaved ? " *" : "" );
    }

    auto MaterialFunctionPanel::DrawDiscardPrompt() -> void {
        if ( mPendingOpen ) {
            ImGui::OpenPopup( kDiscardPopup );
            mPendingOpen = false;
        }

        if ( !imgui::widget::BeginDialog( kDiscardPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
            return;
        }

        ImGui::TextUnformatted( "Discard the unsaved changes to this function?" );

        if ( ImGui::Button( "Discard" ) ) {
            ImGui::CloseCurrentPopup();

            if ( mPendingPath.IsEmpty() ) {
                New();
            }
            else {
                Open( mPendingPath );
            }

            mPendingPath = {};
        }

        ImGui::SameLine();

        if ( ImGui::Button( "Cancel" ) ) {
            ImGui::CloseCurrentPopup();
            mPendingPath = {};
        }

        imgui::widget::EndDialog();
    }

    auto MaterialFunctionPanel::RequestOpen( const filesystem::Path &path ) -> void {
        if ( mUnsaved ) {
            mPendingPath = path;
            mPendingOpen = true;
        }
        else if ( path.IsEmpty() ) {
            New();
        }
        else {
            Open( path );
        }
    }

    auto MaterialFunctionPanel::New() -> void {
        mFunction.SetDocument( MaterialDocument::CreateFunction() );
        mGraph.Reset();
        mPath = {};
        mUnsaved = false;
        Check();
    }

    auto MaterialFunctionPanel::Open( const filesystem::Path &path ) -> void {
        auto function{ ReadMaterialFunction( path ) };

        if ( !function ) {
            mMessage = eastl::string{ "'" } + path.GetC_Str() + "' is not a material function.";
            return;
        }

        mFunction.SetDocument( eastl::move( *function ) );
        mGraph.Reset();
        mPath = path;
        mUnsaved = false;
        Check();
    }

    auto MaterialFunctionPanel::Save( bool choosePath ) -> void {
        auto path{ mPath };

        if ( choosePath || path.IsEmpty() ) {
            const auto extension{ eastl::string{ filesystem::kMikotoMaterialFunctionExtension } };
            path = filesystem::SaveFileDialog( "Function." + extension, { { kFileFilterName, extension.c_str() } } );
        }

        if ( path.IsEmpty() ) {
            return;
        }

        try {
            // Calls in materials pick the new interface up with their Refresh button.
            mPath = WriteMaterialFunction( mFunction.GetDocument(), path );
            mUnsaved = false;
            Check();
        }
        catch ( const std::exception &error ) {
            mMessage = error.what();
        }
    }

    auto MaterialFunctionPanel::DrawGraph() -> void {
        if ( mGraph.Render( mFunction ) ) {
            mUnsaved = true;
            Check();
        }
    }

    auto MaterialFunctionPanel::Check() -> void {
        mMessage = mFunction.Apply() ? eastl::string{} : FormatDiagnostics( mFunction );
        mGraph.InvalidateCode();
    }
}// namespace mikoto::editor
