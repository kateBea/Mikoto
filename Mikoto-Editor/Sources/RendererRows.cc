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

#include <Core/Types.hh>

#include <Core/String.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Application/RendererRows.hh>

namespace mikoto::editor {
    static constexpr core::f32 kLabelWeight{ 3.0f };
    static constexpr core::f32 kValueWeight{ 2.0f };
    static constexpr core::f32 kRowPadding{ 0.22f }; /**< above and below a row, in font sizes */
    static constexpr core::f32 kLineStrength{ 0.06f }; /**< from the panel's color to the text's */

    auto BeginNumberTable( const char *id, const int columns ) -> bool {
        const auto line{ ImLerp( ImGui::GetStyleColorVec4( ImGuiCol_WindowBg ), ImGui::GetStyleColorVec4( ImGuiCol_Text ), kLineStrength ) };
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, ImVec2{ ImGui::GetStyle().CellPadding.x, ImGui::GetFontSize() * kRowPadding } );
        ImGui::PushStyleColor( ImGuiCol_TableBorderLight, line );
        const bool isOpen{ ImGui::BeginTable( id, columns, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_NoSavedSettings ) };
        ImGui::PopStyleColor();

        // Rows read the padding as they begin, so it stays until the end.
        if ( !isOpen ) {
            ImGui::PopStyleVar();
        }

        return isOpen;
    }

    auto EndNumberTable() -> void {
        ImGui::EndTable();
        ImGui::PopStyleVar();
    }

    auto DrawNumberTitles() -> void {
        ImGui::TableNextRow( ImGuiTableRowFlags_Headers );
        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );

        for ( int column{}; column < ImGui::TableGetColumnCount(); ++column ) {
            ImGui::TableNextColumn();
            const auto *name{ ImGui::TableGetColumnName( column ) };

            if ( column == 0 ) {
                imgui::widget::FittedText( name );
            } else {
                RendererMetricValue( name );
            }
        }

        ImGui::PopStyleColor();
    }

    auto BeginRendererRows( const char *id ) -> bool {
        if ( !BeginNumberTable( id, 2 ) ) {
            return false;
        }

        ImGui::TableSetupColumn( "##Label", ImGuiTableColumnFlags_WidthStretch, kLabelWeight );
        ImGui::TableSetupColumn( "##Value", ImGuiTableColumnFlags_WidthStretch, kValueWeight );
        return true;
    }

    auto RendererControlRow( const char *label ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped( "%s", label );

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth( -1.0f );
    }

    auto RendererMetricValue( const char *value ) -> void {
        const core::f32 width{ ImGui::CalcTextSize( value ).x };
        const core::f32 available{ ImGui::GetContentRegionAvail().x };

        if ( width <= available ) {
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + available - width );
            ImGui::TextUnformatted( value );
        }
        else {
            ImGui::TextWrapped( "%s", value );
        }
    }

    auto FormatCount( const core::u64 count ) -> eastl::string {
        constexpr core::usize kGroup{ 3 };
        auto digits{ string::Format( "{}", count ) };

        for ( auto place{ digits.size() }; place > kGroup; ) {
            place -= kGroup;
            digits.insert( place, "," );
        }

        return digits;
    }

    auto RendererMetricRow( const char *label, const char *value, const char *help ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextWrapped( "%s", label );

        if ( help ) {
            imgui::widget::ItemTooltip( "%s", help );
        }

        ImGui::TableNextColumn();
        RendererMetricValue( value );
    }
}// namespace mikoto::editor
