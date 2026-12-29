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

#include <Core/Profiler.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Application/ChoiceCards.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kCardInset{ 0.3f };
    static constexpr f32 kCardTextInset{ 0.6f };
    static constexpr f32 kCardRounding{ 0.4f };

    // In pixels.
    static constexpr f32 kCardOutline{ 2.0f };

    static auto DrawCard( const ChoiceCard &card, const ChoiceCardLayout &layout, const ImVec2 &size, const bool isSelected ) -> bool {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto inset{ fontSize * kCardInset };
        const auto picture{ fontSize * layout.mPictureSize };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 maximum{ minimum.x + size.x, minimum.y + size.y };

        const bool isPressed{ ImGui::InvisibleButton( "##Card", size, ImGuiButtonFlags_EnableNav ) };
        const bool isHovered{ ImGui::IsItemHovered() };
        imgui::SetCursorHandOnLastItemHovered();

        if ( card.mHelp ) {
            imgui::widget::TooltipText( card.mHelp );
        }

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( isHovered ? ImGuiCol_ButtonHovered : ImGuiCol_Button ), fontSize * kCardRounding );

        const ImVec2 pictureMinimum{ minimum.x + inset, minimum.y + inset };
        const ImVec2 pictureMaximum{ layout.mIsBeside ? ImVec2{ minimum.x + picture - inset, maximum.y - inset } : ImVec2{ maximum.x - inset, minimum.y + picture - inset } };

        if ( card.mPicture ) {
            card.mPicture( *draw, pictureMinimum, pictureMaximum );
        }

        // The name, and what it means below it.
        const auto lines{ card.mNote ? 2.0f : 1.0f };
        const auto textTop{ layout.mIsBeside ? minimum.y + ( size.y - ImGui::GetTextLineHeight() * lines ) * 0.5f : minimum.y + picture + inset * 0.5f };
        const ImVec2 text{ minimum.x + ( layout.mIsBeside ? picture : fontSize * kCardTextInset ), textTop };
        draw->PushClipRect( minimum, { maximum.x - inset, maximum.y }, true );
        draw->AddText( text, ImGui::GetColorU32( ImGuiCol_Text ), card.mName );

        if ( card.mNote ) {
            draw->AddText( { text.x, text.y + ImGui::GetTextLineHeight() }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), card.mNote );
        }

        draw->PopClipRect();

        if ( isSelected ) {
            draw->AddRect( minimum, maximum, imgui::GetColorU32( imgui::ThemeColor::eAccent ), fontSize * kCardRounding, ImDrawFlags_None, kCardOutline );
        }

        return isPressed;
    }

    auto DrawChoiceCards( const cstr id, const eastl::span<const ChoiceCard> cards, const ChoiceCardLayout &layout, usize &selected ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( cards.empty() ) {
            return false;
        }

        const auto fontSize{ ImGui::GetFontSize() };
        const auto gap{ ImGui::GetStyle().ItemSpacing.x };
        const auto columns{ layout.mColumns > 0 ? as<usize>( layout.mColumns ) : cards.size() };
        const auto width{ ( ImGui::GetContentRegionAvail().x - gap * as<f32>( columns - 1 ) ) / as<f32>( columns ) };
        const auto textHeight{ ImGui::GetTextLineHeight() * ( cards.front().mNote ? 2.0f : 1.0f ) };
        const ImVec2 size{ glm::max( width, 1.0f ), layout.mIsBeside ? glm::max( textHeight + fontSize * kCardTextInset * 2.0f, fontSize * layout.mPictureSize )
                                                                    : fontSize * ( layout.mPictureSize + kCardInset * 1.5f ) + textHeight };
        const auto before{ selected };
        bool isPressed{};
        ImGui::PushID( id );

        for ( usize index{}; index < cards.size(); ++index ) {
            if ( index % columns > 0 ) {
                ImGui::SameLine( 0.0f, gap );
            }

            ImGui::PushID( as<int>( index ) );

            if ( DrawCard( cards[index], layout, size, index == before ) ) {
                selected = index;
                isPressed = true;
            }

            ImGui::PopID();
        }

        ImGui::PopID();
        return isPressed;
    }

}// namespace mikoto::editor
