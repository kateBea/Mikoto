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

#include <Application/TextureSlot.hh>
#include <Application/TextureTooltip.hh>
#include <Filesystem/FileSystem.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr f32 kPictureInset{ 2.0f };
    static constexpr f32 kUnusedStrength{ 0.3f }; /**< how much of a texture shows that is switched off */

    // A picture of another shape than the button shows its middle.
    static auto DrawPicture( const TextureSlot &slot ) -> bool {
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ kPictureInset, kPictureInset } };
        const imgui::ImGuiScopedStyleVar border{ ImGuiStyleVar_FrameBorderSize, 0.0f };

        // The cross lies over it.
        ImGui::SetNextItemAllowOverlap();

        if ( !slot.mTexture ) {
            const ImVec2 size{ slot.mSize.x + kPictureInset * 2.0f, slot.mSize.y + kPictureInset * 2.0f };
            ImGui::PushStyleColor( ImGuiCol_Button, ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) );
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
            const bool isClicked{ ImGui::Button( ICON_MD_ADD_PHOTO_ALTERNATE "###Picture", size ) };
            ImGui::PopStyleColor( 2 );
            return isClicked;
        }

        const auto width{ static_cast<f32>( slot.mTexture->GetWidth() ) };
        const auto height{ static_cast<f32>( slot.mTexture->GetHeight() ) };
        const auto shown{ glm::min( width / slot.mSize.x, height / slot.mSize.y ) };
        const ImVec2 margin{ ( 1.0f - shown * slot.mSize.x / width ) * 0.5f, ( 1.0f - shown * slot.mSize.y / height ) * 0.5f };
        return ImGui::ImageButton( "###Picture", imgui::ImGuiService::Get()->GetTextureID( slot.mTexture ), slot.mSize, margin,
            { 1.0f - margin.x, 1.0f - margin.y }, { 0.0f, 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f, slot.mIsUsed ? 1.0f : kUnusedStrength } );
    }

    // In the picture's corner while the mouse is over it.
    static auto DrawCross( const ImVec2 &minimum, const ImVec2 &maximum ) -> bool {
        static constexpr f32 kRadius{ 0.5f }; /**< in font sizes */
        static constexpr f32 kArm{ 0.2f };
        static constexpr f32 kWeight{ 0.09f };
        static constexpr f32 kShade{ 0.65f };

        const auto size{ ImGui::GetFontSize() };
        const auto radius{ size * kRadius };
        const auto arm{ size * kArm };
        const ImVec2 middle{ maximum.x - radius - kPictureInset * 2.0f, minimum.y + radius + kPictureInset * 2.0f };
        imgui::widget::PlacedButton( "##Remove", { middle.x - radius, middle.y - radius }, { middle.x + radius, middle.y + radius } );
        const bool isPressed{ ImGui::IsItemClicked() };
        const auto color{ ImGui::IsItemHovered() ? ImGui::GetColorU32( ImGuiCol_Text ) : ImGui::GetColorU32( imgui::widget::GetQuietTextColor() ) };
        imgui::widget::TooltipText( MKT_LOC( "inspector_remove_texture" ) );
        imgui::SetCursorHandOnLastItemHovered();

        auto &draw{ *ImGui::GetWindowDrawList() };
        draw.AddCircleFilled( middle, radius, ImGui::GetColorU32( ImVec4{ 0.0f, 0.0f, 0.0f, kShade } ) );
        draw.AddLine( { middle.x - arm, middle.y - arm }, { middle.x + arm, middle.y + arm }, color, size * kWeight );
        draw.AddLine( { middle.x - arm, middle.y + arm }, { middle.x + arm, middle.y - arm }, color, size * kWeight );
        return isPressed;
    }

    static auto DrawSlotMenu( const TextureSlot &slot, const bool isFilled, bool &isClicked, TextureSlotEdit &edit ) -> void {
        if ( !ImGui::BeginPopupContextItem( "##TextureMenu" ) ) {
            return;
        }

        isClicked |= imgui::widget::MenuItem( MKT_LOC( "texture_slot_choose" ).c_str() );

        if ( slot.mCanBeSwitched ) {
            edit.mIsSwitched = imgui::widget::MenuItem( MKT_LOC( "inspector_use_texture" ).c_str(), nullptr, slot.mIsUsed, isFilled );
        }

        if ( imgui::widget::MenuItem( MKT_LOC( "texture_slot_copy_path" ).c_str(), nullptr, false, !slot.mPath.IsEmpty() ) ) {
            ImGui::SetClipboardText( slot.mPath.GetC_Str() );
        }

        if ( slot.mCanBeRemoved ) {
            ImGui::Separator();
            edit.mIsRemoved |= imgui::widget::MenuItem( MKT_LOC( "inspector_remove_texture" ).c_str(), nullptr, false, isFilled );
        }

        ImGui::EndPopup();
    }

    static auto DrawSlotTexts( const TextureSlot &slot ) -> void {
        if ( !slot.mName.empty() ) {
            ImGui::PushTextWrapPos( 0.0f );
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( slot.mName.data(), slot.mName.data() + slot.mName.size() );
            ImGui::PopTextWrapPos();
        }

        if ( !slot.mPath.IsEmpty() ) {
            const eastl::string file{ slot.mPath.GetFilename() };
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
            imgui::widget::FittedText( file.c_str() );
            ImGui::PopStyleColor();
        }
    }

    auto DrawTextureSlot( const TextureSlot &slot ) -> TextureSlotEdit {
        TextureSlotEdit edit{};
        const bool isFilled{ slot.mTexture || !slot.mPath.IsEmpty() };
        bool isClicked{};
        const eastl::string name{ slot.mName };
        ImGui::PushID( name.c_str() );

        if ( ImGui::BeginTable( "##TextureSlot", 2, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX ) ) {
            ImGui::TableSetupColumn( "Texts", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Picture", ImGuiTableColumnFlags_WidthFixed, slot.mSize.x + kPictureInset * 2.0f );
            ImGui::TableNextColumn();
            DrawSlotTexts( slot );
            ImGui::TableNextColumn();
            isClicked = DrawPicture( slot );

            const auto minimum{ ImGui::GetItemRectMin() };
            const auto maximum{ ImGui::GetItemRectMax() };
            imgui::SetCursorHandOnLastItemHovered();

            if ( ImGui::BeginDragDropTarget() ) {
                if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                    edit.mPicked = filesystem::Path{ static_cast<cstr>( payload->Data ) };
                }

                ImGui::EndDragDropTarget();
            }

            if ( slot.mTexture ) {
                ShowTextureHoverTooltip( slot.mTexture );
            }

            imgui::widget::TooltipText( MKT_LOC( isFilled ? "texture_slot_help" : "sky_picture_help" ) );
            DrawSlotMenu( slot, isFilled, isClicked, edit );

            if ( isFilled && slot.mCanBeRemoved && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect( minimum, maximum ) ) {
                edit.mIsRemoved |= DrawCross( minimum, maximum );
            }

            ImGui::EndTable();
        }

        ImGui::PopID();

        if ( isClicked ) {
            edit.mPicked = filesystem::OpenFileDialog( { { MKT_LOC( "material_editor_texture" ).c_str(), slot.mPatterns } } );
        }

        return edit;
    }

}// namespace mikoto::editor
