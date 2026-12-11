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

#ifndef MIKOTO_LAYERS_EDITOR_WIDGETS_HH
#define MIKOTO_LAYERS_EDITOR_WIDGETS_HH

#include <limits>

#include <EASTL/string_view.h>

#include <imgui.h>

#include <Core/Core.hh>

// Small drawing helpers shared by the editor's menus, bars and status line.
namespace mikoto::editor {
    using namespace mikoto::core;

    MKT_NODISCARD inline auto EditorBeginMenu( const char *label, bool enabled = true ) -> bool {
        // Share a minimum width across dropdowns, including nested menus, while
        // letting ImGui fit longer labels, shortcuts and menu markers automatically.
        const float minimumWidth{ ImGui::GetFontSize() * 13.0f };
        ImGui::SetNextWindowSizeConstraints( ImVec2{ minimumWidth, 0.0f },
            ImVec2{ std::numeric_limits<float>::max(), std::numeric_limits<float>::max() } );
        return ImGui::BeginMenu( label, enabled );
    }

    MKT_NODISCARD inline auto EditorMenuItem( const char *label, const char *shortcut = nullptr, bool selected = false, bool enabled = true ) -> bool {
        return ImGui::MenuItem( label, shortcut, selected, enabled );
    }

    MKT_NODISCARD inline auto EditorMenuItem( const char *label, const char *shortcut, bool *selected, bool enabled = true ) -> bool {
        return ImGui::MenuItem( label, shortcut, selected, enabled );
    }

    MKT_NODISCARD inline auto UtilityBarHeight() -> f32 {
        return ImGui::GetFontSize() + 22.0f;
    }

    inline auto DrawStatusDivider() -> void {
        const float scale{ ImGui::GetFontSize() / 17.0f };
        const float height{ ImGui::GetTextLineHeight() };
        const auto position{ ImGui::GetCursorScreenPos() };
        ImGui::GetWindowDrawList()->AddLine( { position.x + 3.0f * scale, position.y + 2.0f * scale },
            { position.x + 3.0f * scale, position.y + height - 2.0f * scale }, IM_COL32( 80, 83, 88, 255 ) );
        ImGui::Dummy( { 6.0f * scale, height } );
        ImGui::SameLine();
    }

    inline auto DrawStatusField( eastl::string_view text, float width ) -> void {
        // Reserve the field before drawing so changing names cannot move neighbouring items.
        const auto position{ ImGui::GetCursorScreenPos() };
        const float baseline{ ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset };
        const float height{ ImGui::GetTextLineHeight() + baseline };
        const float textWidth{ ImGui::CalcTextSize( text.data(), text.data() + text.size(), false ).x };
        const ImVec4 clip{ position.x, position.y, position.x + width, position.y + height };
        ImGui::Dummy( { width, height } );
        ImGui::GetWindowDrawList()->AddText( ImGui::GetFont(), ImGui::GetFontSize(),
            { position.x, position.y + baseline }, ImGui::GetColorU32( ImGuiCol_Text ),
            text.data(), text.data() + text.size(), 0.0f, &clip );

        if ( textWidth > width ) {
            imgui::widget::TooltipText( text );
        }
    }

    inline auto DrawHeaderGlow( ImVec2 origin, float width, float height, core::float4 color ) -> void {
        auto *draw{ ImGui::GetWindowDrawList() };
        const float gradientWidth{ glm::min( width, 360.0f ) };
        const ImU32 left{ ImGui::GetColorU32( ImVec4{ color.r, color.g, color.b, color.a } ) };
        const ImU32 right{ ImGui::GetColorU32( ImVec4{ color.r, color.g, color.b, 0.0f } ) };
        draw->AddRectFilledMultiColor( origin, { origin.x + gradientWidth, origin.y + height }, left, right, right, left );
    }
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_WIDGETS_HH
