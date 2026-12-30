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

#include <cfloat>

#include <imgui.h>

#include <Application/AddButton.hh>

#include <ImGui/Utility.hh>

namespace mikoto::editor {

    static constexpr core::cstr kMenu{ "AddMenu" };
    static constexpr core::f32 kExtraHeight{ 8.0f };
    static constexpr core::f32 kMenuBorder{ 1.0f };
    static constexpr ImVec2 kMenuPadding{ 12.0f, 12.0f };
    static constexpr ImVec2 kMenuSpacing{ 11.0f, 11.0f };

    auto DrawAddButton( const core::cstr label, const eastl::function<void()> &drawMenu ) -> void {
        ImGui::PushID( label );

        if ( ImGui::Button( label, { -FLT_MIN, ImGui::GetFrameHeight() + kExtraHeight } ) ) {
            ImGui::OpenPopup( kMenu );
        }

        {
            imgui::ImGuiScopedStyleVar border{ ImGuiStyleVar_PopupBorderSize, kMenuBorder };
            imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, kMenuPadding };
            imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, kMenuSpacing };

            if ( ImGui::BeginPopup( kMenu ) ) {
                drawMenu();
                ImGui::EndPopup();
            }
        }

        ImGui::PopID();
    }

}// namespace mikoto::editor
