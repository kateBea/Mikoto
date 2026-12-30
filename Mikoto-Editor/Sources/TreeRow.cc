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

#include <Application/TreeRow.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kIndent{ 1.1f };
    static constexpr f32 kArrow{ 1.3f };
    static constexpr f32 kIcon{ 1.5f };

    auto DrawTreeRow( const TreeRow &row ) -> TreeRowResult {
        const auto unit{ ImGui::GetFontSize() };
        const auto left{ row.mOrigin.x + static_cast<f32>( row.mDepth ) * kIndent * unit };
        const auto textTop{ row.mOrigin.y + ( row.mHeight - unit ) * 0.5f };
        TreeRowResult result{ .mText = { left + ( kArrow + kIcon ) * unit, textTop } };

        if ( row.mHasChildren ) {
            ImGui::SetCursorScreenPos( { left, row.mOrigin.y } );
            result.mIsArrowPressed = ImGui::InvisibleButton( "##Arrow", { kArrow * unit, row.mHeight } );
            imgui::widget::DrawCenteredIcon( row.mIsClosed ? ICON_MD_CHEVRON_RIGHT : ICON_MD_EXPAND_MORE, ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
        }

        ImGui::GetWindowDrawList()->AddText( { left + kArrow * unit, textTop }, row.mColor, row.mIcon );
        return result;
    }
}// namespace mikoto::editor
