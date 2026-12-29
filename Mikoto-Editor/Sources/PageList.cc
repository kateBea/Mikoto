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

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/PageList.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kInset{ 0.9f };     /**< beside the names */
    static constexpr f32 kPadding{ 0.35f };  /**< above and below a name */
    static constexpr f32 kGroupGap{ 0.6f };  /**< between two groups */
    static constexpr f32 kIconWidth{ 1.8f }; /**< of an icon and the gap to its name */
    static constexpr f32 kDotRadius{ 0.22f };
    static constexpr f32 kTitleScale{ 1.3f };

    auto DrawPageListGroup( const cstr nameKey ) -> void {
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{} };
        const auto fontSize{ ImGui::GetFontSize() };
        const auto width{ ImGui::GetContentRegionAvail().x };

        if ( ImGui::GetCursorPosY() > ImGui::GetCursorStartPos().y ) {
            ImGui::Dummy( { width, fontSize * kGroupGap } );
        }

        const auto position{ ImGui::GetCursorScreenPos() };
        ImGui::GetWindowDrawList()->AddText( { position.x + fontSize * kInset, position.y + fontSize * kPadding * 0.5f },
            ImGui::GetColorU32( ImGuiCol_TextDisabled ), MKT_LOC( nameKey ).c_str() );
        ImGui::Dummy( { width, ImGui::GetTextLineHeight() + fontSize * kPadding } );
    }

    auto DrawPageListEntry( const PageListEntry &entry, const bool isSelected ) -> bool {
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{} };
        const auto fontSize{ ImGui::GetFontSize() };
        const auto inset{ fontSize * kInset };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto height{ ImGui::GetTextLineHeight() + fontSize * kPadding * 2.0f };

        // The row reaches both edges, and its texts are drawn over it.
        ImGui::PushID( entry.mNameKey );
        const bool isPicked{ ImGui::Selectable( "##Page", isSelected, ImGuiSelectableFlags_None, { width, height } ) };
        ImGui::PopID();

        const auto minimum{ ImGui::GetItemRectMin() };
        const auto top{ minimum.y + fontSize * kPadding };
        const auto end{ minimum.x + width - inset };
        const auto &name{ MKT_LOC( entry.mNameKey ) };
        const auto nameStart{ minimum.x + inset + ( entry.mIcon ? fontSize * kIconWidth : 0.0f ) };
        auto *draw{ ImGui::GetWindowDrawList() };

        if ( entry.mIcon ) {
            imgui::widget::DrawCenteredIcon( entry.mIcon, { minimum.x + inset, minimum.y }, { minimum.x + inset + fontSize, minimum.y + height } );
        }

        draw->AddText( { nameStart, top }, ImGui::GetColorU32( ImGuiCol_Text ), name.c_str() );

        if ( entry.mIsMarked ) {
            const auto radius{ fontSize * kDotRadius };
            draw->AddCircleFilled( { end - radius, minimum.y + height * 0.5f }, radius, imgui::GetColorU32( imgui::ThemeColor::eAccent ) );
        }

        const auto noteWidth{ ImGui::CalcTextSize( entry.mNote.data(), entry.mNote.data() + entry.mNote.size() ).x };

        if ( noteWidth > 0.0f && nameStart + ImGui::CalcTextSize( name.c_str() ).x + noteWidth + inset * 0.5f <= end ) {
            draw->AddText( { end - noteWidth, top }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), entry.mNote.data(), entry.mNote.data() + entry.mNote.size() );
        }

        return isPicked;
    }

    auto DrawPageTitle( const cstr nameKey, const cstr aboutKey, const f32 reserved ) -> void {
        const auto end{ ImGui::GetCursorPosX() + glm::max( ImGui::GetContentRegionAvail().x - reserved, 1.0f ) };
        ImGui::PushFont( nullptr, ImGui::GetStyle().FontSizeBase * kTitleScale );
        imgui::widget::StrongText( MKT_LOC( nameKey ).c_str() );
        ImGui::PopFont();
        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::PushTextWrapPos( end );
        ImGui::TextUnformatted( MKT_LOC( aboutKey ).c_str() );
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::Spacing();
    }

}// namespace mikoto::editor
