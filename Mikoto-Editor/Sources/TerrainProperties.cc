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

#include <cstdio>

#include <Application/DecalInspector.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/TerrainProperties.hh>
#include <Application/MaterialProperties.hh>

#include <Assets/AssetRegistryService.hh>

#include <Text/LocalizationService.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>

namespace mikoto::editor {

    // Cards of the material layers, in font sizes.
    static constexpr core::f32 kLayerCardSize{ 4.5f };

    auto BeginTerrainTable( core::cstr id ) -> bool {
        if ( !ImGui::BeginTable( id, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings ) ) {
            return false;
        }

        ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch, 0.42f );
        ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, 0.58f );
        return true;
    }

    auto DrawTerrainRow( core::cstr label ) -> void {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex( 0 );
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped( "%s", label );
        ImGui::TableSetColumnIndex( 1 );
        ImGui::SetNextItemWidth( -1.0f );
    }

    auto DrawTerrainNumber( core::cstr key, core::f32 &value, core::float2 range, core::cstr format, core::cstr helpKey ) -> bool {
        DrawTerrainRow( MKT_LOC( key ).c_str() );
        ImGui::PushID( key );
        const bool changed{ DrawFloatProperty( "##Value", &value, range, format, true ) };
        ImGui::PopID();

        if ( helpKey ) {
            imgui::widget::TooltipText( MKT_LOC( helpKey ) );
        }

        return changed;
    }

    auto DrawTerrainChoice( core::cstr key, core::u32 &choice, eastl::span<const core::cstr> labelKeys ) -> bool {
        DrawTerrainRow( MKT_LOC( key ).c_str() );
        bool changed{};
        ImGui::PushID( key );

        if ( ImGui::BeginCombo( "##Choice", MKT_LOC( labelKeys[choice] ).c_str() ) ) {
            for ( core::u32 index{}; index < labelKeys.size(); ++index ) {
                if ( ImGui::Selectable( MKT_LOC( labelKeys[index] ).c_str(), index == choice ) ) {
                    choice = index;
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        ImGui::PopID();
        return changed;
    }

    // Loads the texture a reference names, and gives a plain one until it's there.
    static auto GetPreview( asset::AssetHandle<asset::Texture> &request, const asset::AssetRef<asset::Texture> &reference ) -> renderer::rhi::TextureHandle {
        if ( request.GetRef().GetID() != reference.GetID() ) {
            request = reference.GetPath().IsEmpty() ? asset::AssetHandle<asset::Texture>{} : asset::AssetRegistryService::Get()->Load<asset::Texture>( reference );
        }

        const auto loaded{ request.GetIfReady() };
        return loaded ? loaded->GetResource() : asset::AssetRegistryService::Get()->GetDummyTexture();
    }

    static auto DrawLayerCards( const renderer::TerrainSurfaceSettings &surface, core::u32 &selectedLayer, TerrainLayerPreviews &previews ) -> void {
        const core::f32 size{ ImGui::GetFontSize() * kLayerCardSize };
        const core::f32 spacing{ ImGui::GetStyle().ItemSpacing.x };
        const auto columns{ glm::max( 1u, static_cast<core::u32>( ( ImGui::GetContentRegionAvail().x + spacing ) / ( size + spacing ) ) ) };

        for ( core::u32 index{}; index < renderer::kTerrainSurfaceLayerCount; ++index ) {
            const auto &layer{ surface.mLayers[index] };
            const auto texture{ GetPreview( previews.mCards[index], layer.mAlbedo ) };
            const bool isSelected{ index == selectedLayer };

            if ( index % columns != 0 ) {
                ImGui::SameLine();
            }

            ImGui::PushID( static_cast<int>( index ) );

            if ( ImGui::InvisibleButton( "##Card", { size, size + ImGui::GetTextLineHeightWithSpacing() } ) ) {
                selectedLayer = index;
            }

            const auto minimum{ ImGui::GetItemRectMin() };
            const auto maximum{ ImGui::GetItemRectMax() };
            const ImVec2 corner{ minimum.x + size, minimum.y + size };
            const core::f32 rounding{ ImGui::GetStyle().FrameRounding };
            const auto tint{ glm::pow( glm::clamp( layer.mTint, 0.0f, 1.0f ), core::float3{ 1.0f / 2.2f } ) };
            auto *draw{ ImGui::GetWindowDrawList() };

            draw->PushClipRect( minimum, maximum, true );
            draw->AddImageRounded( imgui::ImGuiService::Get()->GetTextureID( texture ), minimum, corner, { 0.0f, 0.0f }, { 1.0f, 1.0f },
                ImGui::GetColorU32( ImVec4{ tint.x, tint.y, tint.z, 1.0f } ), rounding );
            const auto name{ ImGui::CalcTextSize( layer.mName.c_str() ) };
            draw->AddText( { minimum.x + glm::max( ( size - name.x ) * 0.5f, 0.0f ), corner.y }, ImGui::GetColorU32( ImGuiCol_Text ), layer.mName.c_str() );
            draw->PopClipRect();

            if ( isSelected || ImGui::IsItemHovered() ) {
                draw->AddRect( minimum, corner, imgui::GetColorU32( imgui::ThemeColor::eGizmoActive, isSelected ? 1.0f : 0.5f ), rounding, 0, 2.0f );
            }

            imgui::SetCursorHandOnLastItemHovered();
            ImGui::PopID();
        }
    }

    auto DrawTerrainBasicConfiguration( scene::LandscapeComponent &landscape, eastl::string &error ) -> void {
        ImGui::SeparatorText( MKT_LOC( "terrain_basic_configuration" ).c_str() );
        auto world{ landscape.GetWorldDescription() };
        const auto accept{ [&]( const renderer::WorldDescription &requested, auto apply ) {
            if ( renderer::IsTerrainDescriptionValid( requested ) ) {
                apply();
                error.clear();
            }
            else {
                error = MKT_LOC( "terrain_configuration_limit" );
            }
            world = landscape.GetWorldDescription();
        } };

        if ( ImGui::BeginTable( "##TerrainBasicConfiguration", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch, .42f );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, .58f );

            DrawTerrainRow( MKT_LOC( "terrain_section_quads" ).c_str() );
            const auto sectionLabel{ string::Format( "{} x {}", world.mQuadsPerSection, world.mQuadsPerSection ) };
            if ( ImGui::BeginCombo( "##TerrainSectionQuads", sectionLabel.c_str() ) ) {
                for ( const core::u32 quads: { 7u, 15u, 31u, 63u, 127u, 255u } ) {
                    const auto label{ string::Format( "{} x {}", quads, quads ) };
                    if ( ImGui::Selectable( label.c_str(), quads == world.mQuadsPerSection ) ) {
                        auto candidate{ world };
                        candidate.mQuadsPerSection = quads;
                        accept( candidate, [&] { landscape.SetTerrainSection( quads ); } );
                    }
                }
                ImGui::EndCombo();
            }

            DrawTerrainRow( MKT_LOC( "terrain_sections_per_component" ).c_str() );
            int sections{ core::as<int>( world.mSectionsPerComponent ) - 1 };
            if ( ImGui::Combo( "##TerrainSectionsPerComponent", &sections, "1 x 1\0" "2 x 2\0" ) ) {
                auto candidate{ world };
                candidate.mSectionsPerComponent = core::as<core::u32>( sections + 1 );
                accept( candidate, [&] { landscape.SetSectionsPerComponent( candidate.mSectionsPerComponent ); } );
            }

            DrawTerrainRow( MKT_LOC( "terrain_component_count" ).c_str() );
            int counts[2]{ core::as<int>( world.mComponentsX ), core::as<int>( world.mComponentsY ) };
            if ( ImGui::DragInt2( "##TerrainComponentCount", counts, 1.0f, 1, 256, "%d", ImGuiSliderFlags_AlwaysClamp ) ) {
                auto candidate{ world };
                candidate.mComponentsX = core::as<core::u32>( counts[0] );
                candidate.mComponentsY = core::as<core::u32>( counts[1] );
                accept( candidate, [&] { landscape.SetComponentCount( candidate.mComponentsX, candidate.mComponentsY ); } );
            }

            DrawTerrainRow( MKT_LOC( "terrain_vertex_spacing" ).c_str() );
            auto spacing{ world.mVertexSpacing };
            if ( DrawFloatProperty( "##TerrainVertexSpacing", &spacing, { .001f, 10000.0f }, "%.3f m", true ) ) {
                landscape.SetVertexSpacing( spacing );
                world = landscape.GetWorldDescription();
            }

            DrawTerrainRow( MKT_LOC( "terrain_dimensions" ).c_str() );
            const auto size{ world.GetWorldSize() };
            ImGui::Text( "%.2f x %.2f m", size.x, size.y );
            imgui::widget::TooltipText( MKT_LOC( "terrain_dimensions_help" ) );

            DrawTerrainRow( MKT_LOC( "terrain_vertex_layout" ).c_str() );
            ImGui::Text( "%u x %u", world.GetResolutionX(), world.GetResolutionY() );
            DrawTerrainRow( MKT_LOC( "terrain_vertex_total" ).c_str() );
            ImGui::Text( "%llu", core::as<unsigned long long>( core::u64{ world.GetResolutionX() } * world.GetResolutionY() ) );
            DrawTerrainRow( MKT_LOC( "terrain_triangle_total" ).c_str() );
            ImGui::Text( "%llu", core::as<unsigned long long>( core::u64{ world.GetResolutionX() - 1 } * ( world.GetResolutionY() - 1 ) * 2 ) );

            DrawTerrainRow( MKT_LOC( "terrain_height_scale" ).c_str() );
            auto height{ world.mHeightScale };
            if ( DrawFloatProperty( "##TerrainHeightScale", &height, { 0.0f, 100000.0f }, "%.2f m", true ) ) {
                landscape.SetHeightScale( height );
            }
            DrawTerrainRow( MKT_LOC( "terrain_base_elevation" ).c_str() );
            auto elevation{ world.mBaseElevation };
            if ( DrawFloatProperty( "##TerrainBaseElevation", &elevation, { -100000.0f, 100000.0f }, "%.2f m", true ) ) {
                landscape.SetBaseElevation( elevation );
            }

            DrawTerrainRow( MKT_LOC( "terrain_show_grid" ).c_str() );
            bool grid{ landscape.IsGridVisible() };
            if ( imgui::widget::ToggleSwitch( "##TerrainShowGrid", grid ) ) {
                landscape.SetShowGrid( grid );
            }
            DrawTerrainRow( MKT_LOC( "terrain_show_vertices" ).c_str() );
            bool vertices{ landscape.AreVerticesVisible() };
            if ( imgui::widget::ToggleSwitch( "##TerrainShowVertices", vertices ) ) {
                landscape.SetShowVertices( vertices );
            }
            ImGui::EndTable();
        }
        if ( !error.empty() ) {
            ImGui::TextWrapped( "%s", error.c_str() );
        }
    }

    auto DrawTerrainSurfaceLayers( scene::LandscapeComponent &landscape, core::u32 &selectedLayer, TerrainLayerPreviews &previews ) -> void {
        selectedLayer = glm::min( selectedLayer, renderer::kTerrainSurfaceLayerCount - 1 );
        auto surface{ landscape.GetSurfaceSettings() };
        bool changed{};

        ImGui::SeparatorText( MKT_LOC( "terrain_surface_layers" ).c_str() );

        DrawLayerCards( surface, selectedLayer, previews );

        auto &layer{ surface.mLayers[selectedLayer] };

        if ( BeginTerrainTable( "##TerrainLayerSettings" ) ) {
            char name[128]{};
            std::snprintf( name, sizeof( name ), "%s", layer.mName.c_str() );

            DrawTerrainRow( MKT_LOC( "terrain_layer_name" ).c_str() );

            if ( ImGui::InputText( "##TerrainLayerName", name, sizeof( name ) ) ) {
                layer.mName = name;
                changed = true;
            }

            DrawTerrainRow( MKT_LOC( "terrain_layer_tint" ).c_str() );
            changed |= ImGui::ColorEdit3( "##TerrainLayerTint", &layer.mTint.x );

            DrawTerrainRow( MKT_LOC( "terrain_layer_roughness" ).c_str() );
            changed |= DrawFloatProperty( "##TerrainLayerRoughness", &layer.mRoughness, { .04f, 1.0f }, "%.3f", true );

            DrawTerrainRow( MKT_LOC( "terrain_layer_tiling_x" ).c_str() );
            changed |= DrawFloatProperty( "##TerrainLayerTilingX", &layer.mUVScale.x, { .001f, 10.0f }, "%.3f", true );

            DrawTerrainRow( MKT_LOC( "terrain_layer_tiling_y" ).c_str() );
            changed |= DrawFloatProperty( "##TerrainLayerTilingY", &layer.mUVScale.y, { .001f, 10.0f }, "%.3f", true );

            DrawTerrainRow( MKT_LOC( "terrain_layer_normal_strength" ).c_str() );
            changed |= DrawFloatProperty( "##TerrainLayerNormalStrength", &layer.mNormalStrength, { 0.0f, 4.0f }, "%.3f", true );

            DrawTerrainRow( MKT_LOC( "terrain_layer_automatic" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##TerrainLayerAutomatic", layer.mIsAutomatic );
            imgui::widget::TooltipText( MKT_LOC( "terrain_layer_automatic_help" ) );

            if ( layer.mIsAutomatic ) {
                DrawTerrainRow( MKT_LOC( "terrain_layer_min_height" ).c_str() );
                changed |= DrawFloatProperty( "##TerrainLayerMinHeight", &layer.mHeightRange.x, { -1.0f, layer.mHeightRange.y }, "%.3f", true );

                DrawTerrainRow( MKT_LOC( "terrain_layer_max_height" ).c_str() );
                changed |= DrawFloatProperty( "##TerrainLayerMaxHeight", &layer.mHeightRange.y, { layer.mHeightRange.x, 2.0f }, "%.3f", true );

                DrawTerrainRow( MKT_LOC( "terrain_layer_slope" ).c_str() );
                changed |= DrawFloatProperty( "##TerrainLayerSlope", &layer.mSlopeInfluence, { 0.0f, 1.0f }, "%.3f", true );
            }

            changed |= DrawTerrainNumber( "terrain_layer_relief", layer.mRelief, { 0.0f, renderer::kLargestTerrainRelief }, "%.3f m", "terrain_layer_relief_help" );

            DrawTerrainRow( MKT_LOC( "terrain_layer_blend" ).c_str() );
            changed |= DrawFloatProperty( "##TerrainBlendWidth", &surface.mBlendWidth, { .001f, .5f }, "%.3f", true );

            DrawTerrainRow( MKT_LOC( "terrain_height_blend" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##TerrainHeightBlend", surface.mHeightBlendEnabled );

            DrawTerrainRow( MKT_LOC( "terrain_height_blend_width" ).c_str() );
            changed |= DrawFloatProperty( "##TerrainHeightBlendWidth", &surface.mHeightBlendWidth, { .001f, 1.0f }, "%.3f", true );

            DrawTerrainRow( MKT_LOC( "terrain_elevation_debug" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##TerrainElevationDebug", surface.mShowElevationColors );

            DrawTerrainRow( MKT_LOC( "terrain_virtual_texture" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##TerrainVirtualTexture", surface.mVirtualTexture );

            // The decals the terrain receives: its layers, and the channels it takes.
            DrawTerrainRow( MKT_LOC( "terrain_decal_layers" ).c_str() );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "terrain_decal_layers_help" ).c_str() );
            auto decalLayers{ surface.mDecalLayers & scene::kDecalLayersAll };

            if ( DecalInspector::DrawDecalLayers( "TerrainDecalLayers", decalLayers ) ) {
                surface.mDecalLayers = decalLayers;
                changed = true;
            }

            DrawTerrainRow( MKT_LOC( "terrain_decal_response" ).c_str() );
            auto decalChannels{ surface.mDecalChannels & scene::kDecalChannelAll };

            if ( DecalInspector::DrawDecalResponse( decalChannels, false ) ) {
                surface.mDecalChannels = decalChannels;
                changed = true;
            }

            const auto textureSlot{ [&]( core::u32 slot, core::cstr label, asset::AssetRef<asset::Texture> &reference ) {
                ImGui::PushID( core::as<int>( slot ) );
                DrawTerrainRow( label );
                auto &request{ previews.mTextures[slot] };
                const auto preview{ GetPreview( request, reference ) };
                bool choose{ imgui::widget::PushImageButton( "##LayerPreview", imgui::ImGuiService::Get()->GetTextureID( preview ), { 52, 52 } ) };
                filesystem::Path path{};

                if ( ImGui::BeginDragDropTarget() ) {
                    if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                        path = filesystem::Path{ static_cast<const char *>( payload->Data ) };
                    }

                    ImGui::EndDragDropTarget();
                }

                ImGui::SameLine();
                choose |= ImGui::Button( MKT_LOC( "terrain_choose_texture" ).c_str() );
                ImGui::SameLine();

                if ( imgui::widget::IconButton( "##ClearLayerTexture", ICON_MD_CLOSE, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
                    reference = {};
                    changed = true;
                }

                if ( choose ) {
                    path = filesystem::OpenFileDialog( { { "Texture", "png,jpg,jpeg,bmp,tga,hdr,ktx2" } } );
                }

                if ( !path.IsEmpty() ) {
                    reference = asset::AssetRef<asset::Texture>{ path };
                    changed = true;
                }

                if ( !request.GetError().empty() ) {
                    ImGui::TextWrapped( "%s", request.GetError().c_str() );
                }

                ImGui::PopID();
            } };

            textureSlot( 0, MKT_LOC( "terrain_layer_albedo" ).c_str(), layer.mAlbedo );
            textureSlot( 1, MKT_LOC( "terrain_layer_normal" ).c_str(), layer.mNormal );
            textureSlot( 2, MKT_LOC( "terrain_layer_height" ).c_str(), layer.mHeight );
            ImGui::EndTable();
        }

        changed |= DrawColorGradient( surface.mElevationGradient, GradientDomain::eTerrain );
        if ( changed ) {
            landscape.SetSurfaceSettings( surface );
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "terrain_layers_help" ).c_str() );
    }

}// namespace mikoto::editor
