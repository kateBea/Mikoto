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

#include <imgui.h>

#include <Core/Profiler.hh>
#include <Text/LocalizationService.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Application/EditorState.hh>
#include <Application/UndoHistory.hh>

#include <Panels/HistoryPanel.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    static constexpr f64 kBytesPerMegabyte{ 1024.0 * 1024.0 };

    /** @brief What a step changed, for its tooltip: the asset's path, or the kind of document. */
    static auto GetDocumentLabel( const UndoDocument &document ) -> eastl::string {
        switch ( document.mKind ) {
            case UndoDocumentKind::eScene:
                return MKT_LOC( "undo_document_scene" );
            case UndoDocumentKind::eAsset:
                return document.mName;
            case UndoDocumentKind::eProjectSettings:
                return MKT_LOC( "undo_document_project_settings" );
            case UndoDocumentKind::ePreferences:
                return MKT_LOC( "undo_document_preferences" );
            case UndoDocumentKind::eFiles:
                return MKT_LOC( "undo_document_files" );
        }

        return {};
    }

    HistoryPanel::HistoryPanel( const HistoryPanelCreateInfo &info )
        : Panel{ "History", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_HISTORY, mPanelName );
        mPanelIsVisible = false;
    }

    auto HistoryPanel::OnRender( core::f32 ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            return;
        }

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );
        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );

        auto &undo{ mEditorState->mUndo };
        const auto &steps{ undo.GetSteps() };
        const auto index{ undo.GetIndex() };
        const f32 footerHeight{ ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y };

        // Play changes are discarded on Stop; the history waits for it.
        ImGui::BeginDisabled( !undo.IsEnabled() );

        if ( ImGui::BeginChild( "##HistorySteps", { 0.0f, -footerHeight }, ImGuiChildFlags_Borders ) ) {
            // The state before the oldest remembered step.
            if ( ImGui::Selectable( MKT_LOC( "history_initial_state" ).c_str(), index == 0 ) ) {
                undo.RequestIndex( 0 );
            }

            ImGuiListClipper clipper{};
            clipper.Begin( static_cast<i32>( steps.size() ) );

            // Keep the current step visible when undo or redo moves it.
            if ( index != mShownIndex && index > 0 ) {
                clipper.IncludeItemByIndex( static_cast<i32>( index - 1 ) );
            }

            while ( clipper.Step() ) {
                for ( i32 row{ clipper.DisplayStart }; row < clipper.DisplayEnd; ++row ) {
                    const auto stepIndex{ static_cast<usize>( row ) };
                    const auto &step{ steps[stepIndex] };
                    const bool redoable{ stepIndex >= index };

                    ImGui::PushID( row );

                    if ( redoable ) {
                        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
                    }

                    // Selecting a step applies everything up to and including it.
                    if ( ImGui::Selectable( step.mLabel.c_str(), stepIndex + 1 == index ) ) {
                        undo.RequestIndex( stepIndex + 1 );
                    }

                    if ( redoable ) {
                        ImGui::PopStyleColor();
                    }

                    if ( stepIndex + 1 == index && index != mShownIndex ) {
                        ImGui::SetScrollHereY();
                    }

                    if ( ImGui::IsItemHovered() && !step.mCommands.empty() ) {
                        imgui::widget::ItemTooltip( "%s", GetDocumentLabel( step.mCommands.front()->GetDocument() ).c_str() );
                    }

                    ImGui::PopID();
                }
            }

            mShownIndex = index;
        }

        ImGui::EndChild();
        ImGui::EndDisabled();

        ImGui::TextDisabled( "%zu / %zu  ·  %.1f / %.0f MB", steps.size(), UndoHistory::kStepLimit,
            static_cast<f64>( undo.GetMemorySize() ) / kBytesPerMegabyte,
            static_cast<f64>( UndoHistory::kMemoryBudget ) / kBytesPerMegabyte );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "history_limits_help" ).c_str() );

        ImGui::End();
    }
}// namespace mikoto::editor
