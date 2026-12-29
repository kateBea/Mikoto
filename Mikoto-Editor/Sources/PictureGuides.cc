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

#include <EASTL/algorithm.h>

#include <Application/PictureGuides.hh>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // Thin and light, with a shade so they show on snow as well.
    static constexpr ImU32 kLineColor{ IM_COL32( 255, 255, 255, 110 ) };
    static constexpr ImU32 kLineShade{ IM_COL32( 0, 0, 0, 90 ) };
    static constexpr ImU32 kBarColor{ IM_COL32( 0, 0, 0, 255 ) };

    // The share of the picture that is safe for what happens and for text: SMPTE ST 2046-1.
    static constexpr f32 kActionArea{ 0.93f };
    static constexpr f32 kTextArea{ 0.9f };

    struct PictureShape {
        cstr mName{};
        f32 mShape{};
    };

    static constexpr PictureShape kShapes[]{
        { "2.39 : 1", 2.39f },
        { "2 : 1", 2.0f },
        { "1.85 : 1", 1.85f },
        { "16 : 9", 16.0f / 9.0f },
        { "4 : 3", 4.0f / 3.0f },
        { "1 : 1", 1.0f },
        { "4 : 5", 4.0f / 5.0f },
        { "9 : 16", 9.0f / 16.0f },
    };

    static auto DrawLine( ImDrawList &draw, const ImVec2 &from, const ImVec2 &to ) -> void {
        draw.AddLine( { from.x + 1.0f, from.y + 1.0f }, { to.x + 1.0f, to.y + 1.0f }, kLineShade );
        draw.AddLine( from, to, kLineColor );
    }

    static auto DrawArea( ImDrawList &draw, const ImVec2 &center, const ImVec2 &size, const f32 share ) -> void {
        const ImVec2 half{ size.x * share * 0.5f, size.y * share * 0.5f };
        const ImVec2 minimum{ center.x - half.x, center.y - half.y };
        const ImVec2 maximum{ center.x + half.x, center.y + half.y };
        draw.AddRect( { minimum.x + 1.0f, minimum.y + 1.0f }, { maximum.x + 1.0f, maximum.y + 1.0f }, kLineShade );
        draw.AddRect( minimum, maximum, kLineColor );
    }

    auto DrawPictureGuides( ImDrawList &draw, const ImVec2 &minimum, const ImVec2 &maximum, const PictureGuides &guides ) -> void {
        ImVec2 size{ maximum.x - minimum.x, maximum.y - minimum.y };

        if ( size.x < 1.0f || size.y < 1.0f ) {
            return;
        }

        const ImVec2 center{ minimum.x + size.x * 0.5f, minimum.y + size.y * 0.5f };

        if ( guides.mShape > 0.0f ) {
            size = { eastl::min( size.x, size.y * guides.mShape ), eastl::min( size.y, size.x / guides.mShape ) };
        }

        const ImVec2 first{ center.x - size.x * 0.5f, center.y - size.y * 0.5f };
        const ImVec2 last{ center.x + size.x * 0.5f, center.y + size.y * 0.5f };
        draw.AddRectFilled( minimum, { maximum.x, first.y }, kBarColor );
        draw.AddRectFilled( { minimum.x, last.y }, maximum, kBarColor );
        draw.AddRectFilled( minimum, { first.x, maximum.y }, kBarColor );
        draw.AddRectFilled( { last.x, minimum.y }, maximum, kBarColor );

        if ( guides.mThirds ) {
            for ( const auto share: { 1.0f / 3.0f, 2.0f / 3.0f } ) {
                DrawLine( draw, { first.x + size.x * share, first.y }, { first.x + size.x * share, last.y } );
                DrawLine( draw, { first.x, first.y + size.y * share }, { last.x, first.y + size.y * share } );
            }
        }

        if ( guides.mSafeArea ) {
            DrawArea( draw, center, size, kActionArea );
            DrawArea( draw, center, size, kTextArea );
        }
    }

    auto DrawPictureGuidesButton( PictureGuides &guides ) -> void {
        const auto shown{ guides.mThirds || guides.mSafeArea || guides.mShape > 0.0f };

        if ( imgui::widget::ToggleIconButton( "##PictureGuides", ICON_MDI_GRID, shown, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
            ImGui::OpenPopup( "PictureGuidesMenu" );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "guides_help" ).c_str() );

        if ( !ImGui::BeginPopup( "PictureGuidesMenu" ) ) {
            return;
        }

        imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "guides_thirds" ).c_str(), nullptr, &guides.mThirds );
        imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "guides_safe_area" ).c_str(), nullptr, &guides.mSafeArea );
        ImGui::SeparatorText( MKT_LOC( "guides_bars" ).c_str() );

        if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "guides_no_bars" ).c_str(), nullptr, guides.mShape <= 0.0f ) ) {
            guides.mShape = 0.0f;
        }

        for ( const auto &shape: kShapes ) {
            if ( imgui::widget::MenuItem( shape.mName, nullptr, guides.mShape == shape.mShape ) ) {
                guides.mShape = shape.mShape;
            }
        }

        ImGui::EndPopup();
    }

}// namespace mikoto::editor
