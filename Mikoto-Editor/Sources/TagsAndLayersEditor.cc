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

#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

#include <Application/TagsAndLayersEditor.hh>

namespace mikoto::editor {

    static constexpr ImGuiTableFlags kTableFlags{ ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX };

    // The layer number column fits two digits.
    static constexpr core::f32 kLayerNumberWidth{ 28.0f };

    // The new tag's field takes this share of the row, the Add button the rest.
    static constexpr core::f32 kNewTagWidthShare{ 0.5f };

    static auto DrawTags( scene::TagsAndLayers &edited, eastl::string &newTag ) -> bool {
        bool changed{};
        eastl::optional<core::usize> removed{};

        if ( ImGui::BeginTable( "##tags", 2, kTableFlags ) ) {
            ImGui::TableSetupColumn( "Tag", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Remove", ImGuiTableColumnFlags_WidthFixed );

            // Untagged is every project's and stays.
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled( "%s", scene::kUntagged.data() );
            ImGui::TableNextColumn();

            for ( core::usize index{}; index < edited.mTags.size(); ++index ) {
                ImGui::PushID( static_cast<int>( index ) );
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted( edited.mTags[index].c_str() );
                ImGui::TableNextColumn();

                if ( ImGui::SmallButton( imgui::widget::LocalizedLabel( "preferences_tag_remove" ).c_str() ) ) {
                    removed = index;
                }

                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        if ( removed ) {
            edited.mTags.erase( edited.mTags.begin() + *removed );
            changed = true;
        }

        // The name is kept as it is typed; Enter adds it like the button.
        ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x * kNewTagWidthShare );
        ( void )imgui::widget::InputText( newTag, ImGuiInputTextFlags_None );
        const bool entered{ ImGui::IsItemDeactivated() && ImGui::IsKeyPressed( ImGuiKey_Enter ) };
        ImGui::SameLine();

        const bool valid{ !newTag.empty() && !edited.HasTag( newTag ) };
        ImGui::BeginDisabled( !valid );

        if ( ( ImGui::Button( imgui::widget::LocalizedLabel( "preferences_tag_add" ).c_str() ) || entered ) && valid ) {
            edited.mTags.push_back( newTag );
            newTag.clear();
            changed = true;
        }

        ImGui::EndDisabled();
        return changed;
    }

    static auto DrawLayers( scene::TagsAndLayers &edited ) -> bool {
        bool changed{};

        if ( !ImGui::BeginTable( "##layers", 2, kTableFlags ) ) {
            return false;
        }

        ImGui::TableSetupColumn( "Layer", ImGuiTableColumnFlags_WidthFixed, kLayerNumberWidth );
        ImGui::TableSetupColumn( "Name", ImGuiTableColumnFlags_WidthStretch );

        for ( core::u32 layer{}; layer < scene::kLayerCount; ++layer ) {
            ImGui::PushID( static_cast<int>( layer ) );
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text( "%u", layer );
            ImGui::TableNextColumn();

            if ( layer < scene::kFirstUserLayer ) {
                ImGui::TextDisabled( "%s", edited.mLayers[layer].c_str() );
            }
            else {
                ImGui::SetNextItemWidth( -1.0f );
                changed |= imgui::widget::InputText( edited.mLayers[layer], ImGuiInputTextFlags_None );
            }

            ImGui::PopID();
        }

        ImGui::EndTable();
        return changed;
    }

    // Unity's Layer Collision Matrix: a cell per pair of named layers. The columns run the other
    // way round, so the pairs form a triangle with no pair twice.
    static auto DrawCollisions( scene::TagsAndLayers &edited ) -> bool {
        eastl::vector<core::u32> layers{};

        for ( core::u32 layer{}; layer < scene::kLayerCount; ++layer ) {
            if ( !edited.mLayers[layer].empty() ) {
                layers.push_back( layer );
            }
        }

        bool changed{};
        const auto columns{ static_cast<int>( layers.size() ) + 1 };

        if ( !ImGui::BeginTable( "##collisions", columns, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX, { 0.0f, ImGui::GetFrameHeightWithSpacing() * static_cast<core::f32>( layers.size() + 2 ) } ) ) {
            return false;
        }

        ImGui::TableSetupScrollFreeze( 1, 0 );
        ImGui::TableSetupColumn( "" );

        for ( auto column{ layers.rbegin() }; column != layers.rend(); ++column ) {
            ImGui::TableSetupColumn( edited.mLayers[*column].c_str() );
        }

        ImGui::TableHeadersRow();

        for ( core::usize row{}; row < layers.size(); ++row ) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( edited.mLayers[layers[row]].c_str() );

            for ( auto column{ layers.size() }; column-- > row; ) {
                const auto a{ layers[row] };
                const auto b{ layers[column] };
                bool collide{ scene::DoLayersCollide( edited.mCollisions, a, b ) };

                ImGui::TableNextColumn();
                ImGui::PushID( static_cast<int>( a * scene::kLayerCount + b ) );

                if ( ImGui::Checkbox( "##collide", &collide ) ) {
                    scene::SetLayersCollide( edited.mCollisions, a, b, collide );
                    changed = true;
                }

                if ( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( "%s / %s", edited.mLayers[a].c_str(), edited.mLayers[b].c_str() );
                }

                ImGui::PopID();
            }
        }

        ImGui::EndTable();
        return changed;
    }

    auto TagsAndLayersEditor::Draw( const scene::TagsAndLayers &table, bool editable ) -> eastl::optional<scene::TagsAndLayers> {
        auto edited{ table };
        bool changed{};

        ImGui::BeginDisabled( !editable );
        ImGui::TextDisabled( "%s", MKT_LOC( "preferences_tags" ).c_str() );
        changed |= DrawTags( edited, mNewTag );
        ImGui::TextDisabled( "%s", MKT_LOC( "preferences_layers" ).c_str() );
        changed |= DrawLayers( edited );
        ImGui::TextDisabled( "%s", MKT_LOC( "preferences_layer_collisions" ).c_str() );
        changed |= DrawCollisions( edited );
        ImGui::EndDisabled();

        return changed ? eastl::optional<scene::TagsAndLayers>{ eastl::move( edited ) } : eastl::nullopt;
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
