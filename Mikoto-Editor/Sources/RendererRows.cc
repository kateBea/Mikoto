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

#include <Application/RendererRows.hh>

namespace mikoto::editor {
    static constexpr core::f32 kLabelWeight{ 3.0f };
    static constexpr core::f32 kValueWeight{ 2.0f };

    auto BeginRendererRows( const char *id, const ImGuiTableFlags flags ) -> bool {
        if ( !ImGui::BeginTable( id, 2, flags | ImGuiTableFlags_NoSavedSettings ) ) {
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

    auto RendererMetricRow( const char *label, const char *value ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextWrapped( "%s", label );

        ImGui::TableNextColumn();
        RendererMetricValue( value );
    }
}// namespace mikoto::editor
