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

#include <EASTL/algorithm.h>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Text/LocalizationService.hh>

#include <Application/PropertyWidgets.hh>
#include <Application/TagsAndLayersEditor.hh>

namespace mikoto::editor {

    // In font sizes.
    static constexpr core::f32 kNewTagWidth{ 12.0f };
    static constexpr core::f32 kNumberWidth{ 1.8f };
    static constexpr core::f32 kLayerNameWidth{ 12.0f };

    // A tag with a cross that takes it away, on the same line if there is room. Returns whether the cross was pressed.
    static auto DrawTag( const core::cstr name, const bool isFirst, const core::f32 right ) -> bool {
        const auto &style{ ImGui::GetStyle() };
        const auto height{ ImGui::GetFrameHeight() };
        const auto nameWidth{ ImGui::CalcTextSize( name ).x };
        const auto width{ style.FramePadding.x * 2.0f + nameWidth + height };

        if ( !isFirst && ImGui::GetItemRectMax().x + style.ItemInnerSpacing.x + width <= right ) {
            ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
        }

        const auto minimum{ ImGui::GetCursorScreenPos() };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( minimum, { minimum.x + width, minimum.y + height }, ImGui::GetColorU32( ImGuiCol_Button ), height * 0.5f );
        draw->AddText( { minimum.x + style.FramePadding.x * 2.0f, minimum.y + style.FramePadding.y }, ImGui::GetColorU32( ImGuiCol_Text ), name );
        ImGui::SetCursorScreenPos( { minimum.x + width - height, minimum.y } );
        const imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, height * 0.5f };
        ImGui::PushStyleColor( ImGuiCol_Button, ImVec4{} );
        const bool isPressed{ imgui::widget::IconButton( name, ICON_MD_CLOSE, { height, height } ) };
        ImGui::PopStyleColor();
        imgui::widget::TooltipText( MKT_LOC( "preferences_tag_remove" ) );
        return isPressed;
    }

    auto TagsAndLayersEditor::DrawTags( const scene::TagsAndLayers &table, const bool editable ) -> eastl::optional<scene::TagsAndLayers> {
        eastl::optional<scene::TagsAndLayers> edited{};
        const auto right{ ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x };
        ImGui::BeginDisabled( !editable );

        for ( core::usize index{}; index < table.mTags.size(); ++index ) {
            if ( DrawTag( table.mTags[index].c_str(), index == 0, right ) ) {
                edited = table;
                edited->mTags.erase( edited->mTags.begin() + index );
            }
        }

        // The name is kept as it is typed; Enter adds it like the button.
        ImGui::SetNextItemWidth( ImGui::GetFontSize() * kNewTagWidth );
        ( void )EditText( "##NewTag", mNewTag );
        const bool isEntered{ ImGui::IsItemDeactivated() && ImGui::IsKeyPressed( ImGuiKey_Enter ) };
        ImGui::SameLine();

        const bool isValid{ !mNewTag.empty() && !table.HasTag( mNewTag ) };
        ImGui::BeginDisabled( !isValid );

        if ( ( ImGui::Button( MKT_LOC( "preferences_tag_add" ).c_str() ) || isEntered ) && isValid ) {
            edited = table;
            edited->mTags.push_back( mNewTag );
            mNewTag.clear();
        }

        ImGui::EndDisabled();
        ImGui::EndDisabled();
        return edited;
    }

    // Unity's Layer Collision Matrix, beside the layers' names: the columns run the other way round, so the pairs form a
    // triangle with no pair twice. Layers without a name have no cells.
    auto TagsAndLayersEditor::DrawLayers( const scene::TagsAndLayers &table, const bool editable ) const -> eastl::optional<scene::TagsAndLayers> {
        eastl::vector<core::u32> named{};

        for ( core::u32 layer{}; layer < scene::kLayerCount; ++layer ) {
            if ( !table.mLayers[layer].empty() ) {
                named.push_back( layer );
            }
        }

        // The rows of all layers, the slanted titles and the scroll bar.
        static constexpr core::f32 kTitleRows{ 5.0f };

        const auto fontSize{ ImGui::GetFontSize() };
        const auto rowHeight{ ImGui::GetFrameHeight() + ImGui::GetStyle().CellPadding.y * 2.0f };
        const auto height{ rowHeight * ( static_cast<core::f32>( scene::kLayerCount ) + kTitleRows ) };
        const auto columns{ static_cast<int>( named.size() ) + 2 };

        if ( !ImGui::BeginTable( "Layers", columns, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX, { 0.0f, height } ) ) {
            return eastl::nullopt;
        }

        ImGui::TableSetupScrollFreeze( 2, 0 );
        ImGui::TableSetupColumn( "##Number", ImGuiTableColumnFlags_WidthFixed, fontSize * kNumberWidth );
        ImGui::TableSetupColumn( "##Name", ImGuiTableColumnFlags_WidthFixed, fontSize * kLayerNameWidth );

        for ( auto column{ named.rbegin() }; column != named.rend(); ++column ) {
            ImGui::TableSetupColumn( table.mLayers[*column].c_str(), ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_AngledHeader, ImGui::GetFrameHeight() );
        }

        ImGui::TableAngledHeadersRow();
        eastl::optional<scene::TagsAndLayers> edited{};
        ImGui::BeginDisabled( !editable );

        for ( core::u32 layer{}; layer < scene::kLayerCount; ++layer ) {
            ImGui::PushID( static_cast<int>( layer ) );
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled( "%u", layer );
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -1.0f );

            // The first ones are every project's.
            ImGui::BeginDisabled( layer < scene::kFirstUserLayer );

            if ( auto name{ table.mLayers[layer] }; EditText( "##Name", name ) ) {
                edited = table;
                edited->mLayers[layer] = eastl::move( name );
            }

            ImGui::EndDisabled();

            for ( auto column{ named.rbegin() }; !table.mLayers[layer].empty() && column != named.rend() && *column >= layer; ++column ) {
                bool collides{ scene::DoLayersCollide( table.mCollisions, layer, *column ) };
                ImGui::TableNextColumn();
                ImGui::PushID( static_cast<int>( *column ) );

                if ( imgui::widget::CheckBox( "##Collides", collides ) ) {
                    edited = table;
                    scene::SetLayersCollide( edited->mCollisions, layer, *column, collides );
                }

                imgui::widget::ItemTooltip( "%s / %s", table.mLayers[layer].c_str(), table.mLayers[*column].c_str() );
                ImGui::PopID();
            }

            ImGui::PopID();
        }

        ImGui::EndDisabled();
        ImGui::EndTable();
        return edited;
    }

    auto GetLayerLabel( const scene::TagsAndLayers &table, const core::u32 layer ) -> eastl::string {
        const auto &name{ table.mLayers[layer] };
        return name.empty() ? string::Format( "{}", layer ) : string::Format( "{}: {}", layer, name.c_str() );
    }

    auto DrawLayerChoices( const core::u32 current ) -> eastl::optional<core::u32> {
        const auto &table{ scene::ProjectTagsAndLayers::Get() };
        eastl::optional<core::u32> picked{};

        for ( core::u32 layer{}; layer < scene::kLayerCount; ++layer ) {
            if ( table.mLayers[layer].empty() && layer != current ) {
                continue;
            }

            if ( ImGui::Selectable( GetLayerLabel( table, layer ).c_str(), layer == current ) ) {
                picked = layer;
            }
        }

        return picked;
    }

    auto DrawTagChoices( const eastl::string_view current ) -> eastl::optional<eastl::string> {
        eastl::optional<eastl::string> picked{};

        if ( ImGui::Selectable( scene::kUntagged.data(), current.empty() ) ) {
            picked = eastl::string{ scene::kUntagged };
        }

        for ( const auto &tag: scene::ProjectTagsAndLayers::Get().mTags ) {
            if ( ImGui::Selectable( tag.c_str(), current == eastl::string_view{ tag } ) ) {
                picked = tag;
            }
        }

        return picked;
    }
}// namespace mikoto::editor
