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

#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Application/Toolbar.hh>

#include <Core/Profiler.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

namespace mikoto::editor {

    // Sizes at the default font size.
    static constexpr core::f32 kDefaultFontSize{ 17.0f };
    static constexpr core::f32 kItemGap{ 5.0f };
    static constexpr core::f32 kLabelPadding{ 6.0f };
    static constexpr core::f32 kLabelGap{ 6.0f };
    static constexpr core::f32 kArrowWidth{ 16.0f };
    static constexpr core::f32 kDividerWidth{ 9.0f };
    static constexpr core::f32 kDividerInset{ 5.0f };
    static constexpr core::f32 kHandleLength{ 12.0f };
    static constexpr core::f32 kHandleDotRadius{ 1.3f };
    static constexpr core::f32 kHandleDotGap{ 5.0f };
    static constexpr core::f32 kMenuMarkSize{ 5.0f };
    static constexpr core::f32 kMenuMarkInset{ 3.0f };
    static constexpr core::f32 kMenuGap{ 4.0f };
    static constexpr core::f32 kMenuPadding{ 10.0f };
    static constexpr core::f32 kMaximumMenuHeight{ 900.0f };

    // The text color laid over a tool under the mouse and a pressed one, and over an active one.
    static constexpr core::f32 kHoveredOpacity{ 0.10f };
    static constexpr core::f32 kPressedOpacity{ 0.18f };
    static constexpr core::f32 kActiveHoveredOpacity{ 0.85f };

    // How strong the handle's dots and the mark of a menu show.
    static constexpr core::f32 kMarkOpacity{ 0.5f };

    static constexpr core::cstr kMenuPopup{ "##Menu" };

    MKT_NODISCARD static auto GetScale() -> core::f32 {
        return ImGui::GetFontSize() / kDefaultFontSize;
    }

    MKT_NODISCARD static auto ShowsLabel( const ToolbarItem &item, const bool compact ) -> bool {
        return !item.mLabel.empty() && ( !compact || item.mAlwaysShowsLabel );
    }

    // The width of the icon and its label, without the arrow.
    MKT_NODISCARD static auto GetFaceWidth( const ToolbarItem &item, const bool compact ) -> core::f32 {
        const auto scale{ GetScale() };

        if ( !ShowsLabel( item, compact ) ) {
            return Toolbar::kItemWidth * scale;
        }

        const auto labelWidth{ glm::max( ImGui::CalcTextSize( item.mLabel.c_str() ).x, ImGui::CalcTextSize( item.mWidestLabel.c_str() ).x ) };
        return ImGui::CalcTextSize( item.mIcon.c_str() ).x + labelWidth + ( 2.0f * kLabelPadding + kLabelGap ) * scale;
    }

    MKT_NODISCARD static auto GetItemWidth( const ToolbarItem &item, const bool compact ) -> core::f32 {
        return GetFaceWidth( item, compact ) + ( item.mMenu ? kArrowWidth * GetScale() : 0.0f );
    }

    // A flat button: nothing behind it at rest, the accent color while its tool is active.
    static auto DrawButton( const core::cstr id, const ImVec2 &minimum, const ImVec2 &maximum, const bool active ) -> bool {
        ImGui::SetCursorScreenPos( minimum );
        const bool clicked{ ImGui::InvisibleButton( id, { maximum.x - minimum.x, maximum.y - minimum.y } ) };
        const bool hovered{ ImGui::IsItemHovered() };
        ImU32 color{};

        if ( active ) {
            color = imgui::GetColorU32( imgui::ThemeColor::eAccent, hovered ? kActiveHoveredOpacity : 1.0f );
        }
        else if ( hovered ) {
            color = imgui::GetColorU32( imgui::ThemeColor::eOverlayText, ImGui::IsItemActive() ? kPressedOpacity : kHoveredOpacity );
        }

        if ( color ) {
            ImGui::GetWindowDrawList()->AddRectFilled( minimum, maximum, color, Toolbar::kRounding * GetScale() );
        }

        imgui::SetCursorHandOnLastItemHovered();
        return clicked;
    }

    // The room between a tool and its menu.
    MKT_NODISCARD static auto GetMenuGap() -> core::f32 {
        return ( Toolbar::kInset + kMenuGap ) * GetScale();
    }

    Toolbar::Toolbar( const ToolbarDirection direction )
        : mDirection{ direction } {
    }

    auto Toolbar::IsVertical() const -> bool {
        return mDirection == ToolbarDirection::eVertical;
    }

    // Opens under the tool, or over it in the lower half of the window, and never past its edge. A vertical
    // toolbar's opens beside it.
    auto Toolbar::DrawMenu( const ToolbarItem &item, const ImVec2 &minimum, const ImVec2 &maximum ) const -> bool {
        if ( !ImGui::IsPopupOpen( kMenuPopup ) ) {
            return false;
        }

        const auto scale{ GetScale() };
        const auto gap{ GetMenuGap() };
        const auto windowMinimum{ ImGui::GetWindowPos() };
        const auto windowSize{ ImGui::GetWindowSize() };
        const bool isRight{ ( minimum.x + maximum.x ) * 0.5f > windowMinimum.x + windowSize.x * 0.5f };
        const bool isLow{ maximum.y > windowMinimum.y + windowSize.y * 0.5f };

        const ImVec2 beside{ isRight ? minimum.x - gap : maximum.x + gap, isLow ? maximum.y : minimum.y };
        const ImVec2 under{ isRight ? maximum.x : minimum.x, isLow ? minimum.y - gap : maximum.y + gap };

        ImGui::SetNextWindowPos( IsVertical() ? beside : under, ImGuiCond_Always, { isRight ? 1.0f : 0.0f, isLow ? 1.0f : 0.0f } );

        if ( item.mMenuWidth > 0.0f ) {
            const auto width{ item.mMenuWidth * scale };
            ImGui::SetNextWindowSizeConstraints( { width, 0.0f }, { width, kMaximumMenuHeight * scale } );
        }

        // Not every window has padding of its own.
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ kMenuPadding, kMenuPadding } };

        if ( !ImGui::BeginPopup( kMenuPopup ) ) {
            return false;
        }

        item.mMenu();
        ImGui::EndPopup();
        return true;
    }

    auto Toolbar::Add( ToolbarItem item ) -> void {
        mEntries.push_back( { .mKind = EntryKind::eTool, .mItem = eastl::move( item ) } );
    }

    auto Toolbar::AddHandle() -> void {
        mEntries.push_back( { .mKind = EntryKind::eHandle } );
    }

    auto Toolbar::AddDivider() -> void {
        mEntries.push_back( { .mKind = EntryKind::eDivider } );
    }

    auto Toolbar::GetEntrySize( const Entry &entry, const bool compact ) const -> ImVec2 {
        const auto scale{ GetScale() };

        if ( entry.mKind == EntryKind::eTool ) {
            return { IsVertical() ? kItemWidth * scale : GetItemWidth( entry.mItem, compact ), kItemHeight * scale };
        }

        const auto length{ ( entry.mKind == EntryKind::eHandle ? kHandleLength : kDividerWidth ) * scale };
        return IsVertical() ? ImVec2{ kItemWidth * scale, length } : ImVec2{ length, kItemHeight * scale };
    }

    auto Toolbar::GetSize( const bool compact ) const -> ImVec2 {
        const auto scale{ GetScale() };
        core::f32 length{ 2.0f * kInset * scale };

        for ( const auto &entry: mEntries ) {
            const auto size{ GetEntrySize( entry, compact ) };
            length += IsVertical() ? size.y : size.x;
        }

        if ( !mEntries.empty() ) {
            length += static_cast<core::f32>( mEntries.size() - 1 ) * kItemGap * scale;
        }

        return IsVertical() ? ImVec2{ ( kItemWidth + 2.0f * kInset ) * scale, length } : ImVec2{ length, kHeight * scale };
    }

    auto Toolbar::Draw( const ImVec2 &minimum, const bool compact ) const -> bool {
        MKT_BEGIN_PROFILER();
        const auto scale{ GetScale() };
        auto *draw{ ImGui::GetWindowDrawList() };
        ImVec2 position{ minimum.x + kInset * scale, minimum.y + kInset * scale };
        bool used{};

        for ( const auto &entry: mEntries ) {
            const auto size{ GetEntrySize( entry, compact ) };
            const ImVec2 middle{ ImFloor( position.x + size.x * 0.5f ), ImFloor( position.y + size.y * 0.5f ) };

            switch ( entry.mKind ) {
                case EntryKind::eTool:
                    used |= DrawItem( entry.mItem, position, compact );
                    break;

                case EntryKind::eHandle:
                    for ( int dot{ -1 }; dot <= 1; ++dot ) {
                        const auto offset{ static_cast<core::f32>( dot ) * kHandleDotGap * scale };
                        const ImVec2 center{ IsVertical() ? ImVec2{ middle.x + offset, middle.y } : ImVec2{ middle.x, middle.y + offset } };
                        draw->AddCircleFilled( center, kHandleDotRadius * scale, imgui::GetColorU32( imgui::ThemeColor::eOverlayText, kMarkOpacity ) );
                    }
                    break;

                case EntryKind::eDivider: {
                    const auto inset{ kDividerInset * scale };
                    const ImVec2 start{ IsVertical() ? ImVec2{ position.x + inset, middle.y } : ImVec2{ middle.x, position.y + inset } };
                    const ImVec2 end{ IsVertical() ? ImVec2{ position.x + size.x - inset, middle.y } : ImVec2{ middle.x, position.y + size.y - inset } };
                    draw->AddLine( start, end, imgui::GetColorU32( imgui::ThemeColor::eOverlayDivider ) );
                    break;
                }
            }

            auto &next{ IsVertical() ? position.y : position.x };
            next += ( IsVertical() ? size.y : size.x ) + kItemGap * scale;
        }

        return used;
    }

    auto Toolbar::DrawItem( const ToolbarItem &item, const ImVec2 &minimum, const bool compact ) const -> bool {
        const auto scale{ GetScale() };
        const auto itemWidth{ IsVertical() ? kItemWidth * scale : GetItemWidth( item, compact ) };
        const auto faceRight{ IsVertical() ? minimum.x + itemWidth : minimum.x + GetFaceWidth( item, compact ) };
        const ImVec2 maximum{ minimum.x + itemWidth, minimum.y + kItemHeight * scale };
        const bool showsLabel{ !IsVertical() && ShowsLabel( item, compact ) };
        bool opensMenu{};

        ImGui::PushID( item.mId );
        ImGui::BeginDisabled( !item.mIsEnabled );

        // The face, and the arrow unless both do the same.
        if ( DrawButton( "##Face", minimum, { item.mClick ? faceRight : maximum.x, maximum.y }, item.mIsActive ) ) {
            if ( item.mClick ) {
                item.mClick();
            }
            else {
                opensMenu = true;
            }
        }

        imgui::widget::ItemTooltip( "%s", item.mTooltip.c_str() );
        bool used{ ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) || ImGui::IsItemActive() };

        if ( IsVertical() ) {
            opensMenu |= item.mMenu && ImGui::IsItemClicked( ImGuiMouseButton_Right );
        }
        else if ( item.mMenu && item.mClick ) {
            opensMenu |= DrawButton( "##Arrow", { faceRight, minimum.y }, maximum, false );
            used |= ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) || ImGui::IsItemActive();
        }

        {
            // Not the theme's own text color: the overlay is dark in light themes too.
            const imgui::ImGuiScopedColor text{ ImGuiCol_Text, imgui::GetColor( item.mIsActive ? imgui::ThemeColor::eAccentText : imgui::ThemeColor::eOverlayText ) };

            if ( showsLabel ) {
                const auto iconLeft{ minimum.x + kLabelPadding * scale };
                const auto iconRight{ iconLeft + ImGui::CalcTextSize( item.mIcon.c_str() ).x };
                imgui::widget::DrawCenteredIcon( item.mIcon.c_str(), { iconLeft, minimum.y }, { iconRight, maximum.y } );
                ImGui::GetWindowDrawList()->AddText( { iconRight + kLabelGap * scale, ( minimum.y + maximum.y - ImGui::GetFontSize() ) * 0.5f },
                    ImGui::GetColorU32( ImGuiCol_Text ), item.mLabel.c_str() );
            }
            else {
                imgui::widget::DrawCenteredIcon( item.mIcon.c_str(), minimum, { faceRight, maximum.y } );
            }
        }

        if ( item.mMenu && IsVertical() ) {
            // No room for an arrow: a corner tells that there is more.
            const auto side{ kMenuMarkSize * scale };
            const ImVec2 corner{ maximum.x - kMenuMarkInset * scale, maximum.y - kMenuMarkInset * scale };
            const auto color{ item.mIsActive ? imgui::ThemeColor::eAccentText : imgui::ThemeColor::eOverlayText };
            ImGui::GetWindowDrawList()->AddTriangleFilled( { corner.x, corner.y - side }, corner, { corner.x - side, corner.y }, imgui::GetColorU32( color, kMarkOpacity ) );
        }
        else if ( item.mMenu ) {
            const imgui::ImGuiScopedColor text{ ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eOverlayText ) };
            imgui::widget::DrawCenteredIcon( ICON_MD_EXPAND_MORE, { faceRight, minimum.y }, maximum );
        }

        ImGui::EndDisabled();

        if ( opensMenu ) {
            ImGui::OpenPopup( kMenuPopup );
        }

        if ( item.mMenu ) {
            used |= DrawMenu( item, minimum, maximum );
        }

        ImGui::PopID();
        return used;
    }
}// namespace mikoto::editor
