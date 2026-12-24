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

#include <glm/glm.hpp>

#include <Application/PropertyWidgets.hh>
#include <Application/TerrainGrassInspector.hh>
#include <Application/TerrainProperties.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    auto TerrainGrassInspector::Draw( scene::LandscapeComponent &landscape ) -> void {
        auto surface{ landscape.GetSurfaceSettings() };
        auto &grass{ surface.mGrass };
        bool changed{};
        if ( BeginTerrainTable( "##TerrainGrassSettings" ) ) {
            DrawTerrainRow( MKT_LOC( "terrain_grass_enabled" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##GrassEnabled", grass.mEnabled );
            DrawTerrainRow( MKT_LOC( "terrain_grass_mesh_mode" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##GrassCustomMesh", grass.mUseCustomMesh );
            if ( grass.mUseCustomMesh ) {
                DrawTerrainRow( MKT_LOC( "terrain_grass_mesh" ).c_str() );
                const auto label{ grass.mMesh.GetPath().IsEmpty() ? MKT_LOC( "terrain_grass_choose_mesh" ) : eastl::string{ grass.mMesh.GetPath().GetStem() } };
                bool choose{ ImGui::Button( label.c_str(), ImVec2{ -ImGui::GetFrameHeight() - 4, 0 } ) };
                if ( ImGui::IsItemHovered() && !grass.mMesh.GetPath().IsEmpty() ) {
                    ImGui::SetTooltip( "%s", grass.mMesh.GetPath().GetC_Str() );
                }
                filesystem::Path path{};
                if ( ImGui::BeginDragDropTarget() ) {
                    if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_MODEL" ) } ) {
                        path = filesystem::Path{ static_cast<const char *>( payload->Data ) };
                    }
                    ImGui::EndDragDropTarget();
                }
                ImGui::SameLine();
                if ( imgui::widget::IconButton( "##ClearGrassMesh", ICON_MD_CLOSE, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
                    grass.mMesh = {};
                    grass.mMeshIndex = 0;
                    changed = true;
                }
                if ( choose ) {
                    path = filesystem::OpenFileDialog( { { "Model", "gltf,glb,fbx,obj" } } );
                }
                if ( !path.IsEmpty() ) {
                    grass.mMesh = asset::AssetRef<asset::Model>{ path };
                    grass.mMeshIndex = 0;
                    changed = true;
                }
                if ( mMeshPreview.GetRef().GetID() != grass.mMesh.GetID() ) {
                    mMeshPreview = grass.mMesh.GetID() ? asset::AssetRegistryService::Get()->Load<asset::Model>( grass.mMesh ) : asset::AssetHandle<asset::Model>{};
                }
                DrawTerrainRow( MKT_LOC( "terrain_grass_mesh_index" ).c_str() );
                const auto model{ mMeshPreview.GetIfReady() };
                const int maximum{ model ? glm::max( 0, static_cast<int>( model->GetMeshNodeCount() ) - 1 ) : 8191 };
                int meshIndex{ static_cast<int>( glm::min( grass.mMeshIndex, static_cast<core::u32>( maximum ) ) ) };
                if ( ImGui::DragInt( "##GrassMeshIndex", &meshIndex, 1, 0, maximum ) ) {
                    grass.mMeshIndex = static_cast<core::u32>( meshIndex );
                    changed = true;
                }
                DrawTerrainRow( MKT_LOC( "terrain_grass_mesh_weight" ).c_str() );
                changed |= DrawFloatProperty( "##GrassMeshWeight", &grass.mMeshWeight, { 0.0f, 10.0f }, "%.3f", false );
            }
            DrawTerrainRow( MKT_LOC( "terrain_grass_occlusion" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##GrassOcclusion", grass.mOcclusionEnabled );
            DrawTerrainRow( MKT_LOC( "terrain_grass_layer" ).c_str() );
            if ( ImGui::BeginCombo( "##GrassLayer", surface.mLayers[grass.mLayer].mName.c_str() ) ) {
                for ( core::u32 layer{}; layer < renderer::kTerrainSurfaceLayerCount; ++layer ) {
                    ImGui::PushID( core::as<int>( layer ) );
                    if ( ImGui::Selectable( surface.mLayers[layer].mName.c_str(), grass.mLayer == layer ) ) {
                        grass.mLayer = layer;
                        changed = true;
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            DrawTerrainRow( MKT_LOC( grass.mUseCustomMesh ? "terrain_grass_instance_density" : "terrain_grass_density" ).c_str() );
            changed |= DrawFloatProperty( "##GrassDensity", &grass.mDensity, { .1f, 100.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( grass.mUseCustomMesh ? "terrain_grass_instance_height" : "terrain_grass_height" ).c_str() );
            changed |= DrawFloatProperty( "##GrassHeight", &grass.mHeight, { .05f, 4.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( grass.mUseCustomMesh ? "terrain_grass_instance_width" : "terrain_grass_width" ).c_str() );
            changed |= DrawFloatProperty( "##GrassWidth", &grass.mWidth, { .002f, grass.mUseCustomMesh ? 4.0f : .3f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_bend" ).c_str() );
            changed |= DrawFloatProperty( "##GrassBend", &grass.mBend, { 0.0f, 1.5f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_clump" ).c_str() );
            changed |= DrawFloatProperty( "##GrassClumpSize", &grass.mClumpSize, { .2f, 20.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_distance" ).c_str() );
            changed |= DrawFloatProperty( "##GrassViewDistance", &grass.mViewDistance, { 5.0f, renderer::kMaxGrassViewDistance }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_lod" ).c_str() );
            changed |= DrawFloatProperty( "##GrassLodDistance", &grass.mLodDistance, { 1.0f, grass.mViewDistance }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_slope" ).c_str() );
            changed |= DrawFloatProperty( "##GrassMaxSlope", &grass.mMaxSlope, { 0.0f, 80.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_min_elevation" ).c_str() );
            changed |= DrawFloatProperty( "##GrassMinElevation", &grass.mMinElevation, { -1000.0f, 1000.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_max_elevation" ).c_str() );
            changed |= DrawFloatProperty( "##GrassMaxElevation", &grass.mMaxElevation, { -1000.0f, 10000.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_wind_speed" ).c_str() );
            changed |= DrawFloatProperty( "##GrassWindSpeed", &grass.mWindSpeed, { 0.0f, 30.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_wind_strength" ).c_str() );
            changed |= DrawFloatProperty( "##GrassWindStrength", &grass.mWindStrength, { 0.0f, 1.5f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_wind_x" ).c_str() );
            changed |= DrawFloatProperty( "##GrassWindDirection.x", &grass.mWindDirection.x, { -1.0f, 1.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_wind_z" ).c_str() );
            changed |= DrawFloatProperty( "##GrassWindDirection.y", &grass.mWindDirection.y, { -1.0f, 1.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_ao" ).c_str() );
            changed |= DrawFloatProperty( "##GrassAO", &grass.mAmbientOcclusion, { 0, 1 }, "%.2f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_cast_shadows" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##GrassCastShadows", grass.mCastShadows );
            DrawTerrainRow( MKT_LOC( "terrain_grass_contact_shadows" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##GrassContactShadows", grass.mContactShadows );
            DrawTerrainRow( MKT_LOC( "terrain_grass_shadow_density" ).c_str() );
            changed |= DrawFloatProperty( "##GrassShadowDensity", &grass.mShadowDensity, { 0, 2 }, "%.2f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_self_shadow" ).c_str() );
            changed |= DrawFloatProperty( "##GrassSelfShadow", &grass.mSelfShadow, { 0, 1 }, "%.2f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_roughness" ).c_str() );
            changed |= DrawFloatProperty( "##GrassRoughness", &grass.mRoughness, { .25f, 1 }, "%.2f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_clump_strength" ).c_str() );
            changed |= DrawFloatProperty( "##GrassClumpStrength", &grass.mClumpStrength, { 0.0f, 4.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_height_variation" ).c_str() );
            changed |= DrawFloatProperty( "##GrassHeightVariation", &grass.mHeightVariation, { 0.0f, 1.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_far_lod" ).c_str() );
            changed |= DrawFloatProperty( "##GrassFarLodDistance", &grass.mFarLodDistance, { grass.mLodDistance, grass.mViewDistance }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_min_density" ).c_str() );
            changed |= DrawFloatProperty( "##GrassMinDensity", &grass.mMinDensity, { .01f, 1.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_width_compensation" ).c_str() );
            changed |= DrawFloatProperty( "##GrassWidthCompensation", &grass.mWidthCompensation, { 0.0f, 1.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_wind_frequency" ).c_str() );
            changed |= DrawFloatProperty( "##GrassWindFrequency", &grass.mWindFrequency, { .001f, 1.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_flutter" ).c_str() );
            changed |= DrawFloatProperty( "##GrassWindFlutter", &grass.mWindFlutter, { 0.0f, 1.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_wind_distance" ).c_str() );
            changed |= DrawFloatProperty( "##GrassWindDistance", &grass.mWindDistance, { 1.0f, renderer::kMaxGrassViewDistance }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_translucency" ).c_str() );
            changed |= DrawFloatProperty( "##GrassTranslucency", &grass.mTranslucency, { 0.0f, 1.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_translucency_power" ).c_str() );
            changed |= DrawFloatProperty( "##GrassTranslucencyPower", &grass.mTranslucencyPower, { 1.0f, 8.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_rounding" ).c_str() );
            changed |= DrawFloatProperty( "##GrassNormalRounding", &grass.mNormalRounding, { 0.0f, .5f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_dryness" ).c_str() );
            changed |= DrawFloatProperty( "##GrassDryAmount", &grass.mDryAmount, { 0.0f, 1.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_color_variation" ).c_str() );
            changed |= DrawFloatProperty( "##GrassColorVariation", &grass.mColorVariation, { 0.0f, 1.0f }, "%.3f", false );
            DrawTerrainRow( MKT_LOC( "terrain_grass_root" ).c_str() );
            changed |= ImGui::ColorEdit3( "##GrassRoot", &grass.mRootColor.x );
            DrawTerrainRow( MKT_LOC( "terrain_grass_tip" ).c_str() );
            changed |= ImGui::ColorEdit3( "##GrassTip", &grass.mTipColor.x );
            DrawTerrainRow( MKT_LOC( "terrain_grass_mid" ).c_str() );
            changed |= ImGui::ColorEdit3( "##GrassMid", &grass.mMidColor.x );
            DrawTerrainRow( MKT_LOC( "terrain_grass_dry" ).c_str() );
            changed |= ImGui::ColorEdit3( "##GrassDry", &grass.mDryColor.x );

            // Each entry shares the placement grid; weights select a model
            // for each root rather than adding overlapping full fields.
            if ( grass.mUseCustomMesh ) {
                mVariantPreviews.resize( grass.mMeshVariants.size() );
                for ( core::usize index{}; index < grass.mMeshVariants.size(); ) {
                    ImGui::PushID( static_cast<int>( index ) );
                    auto &variant{ grass.mMeshVariants[index] };
                    auto &preview{ mVariantPreviews[index] };
                    DrawTerrainRow( MKT_LOC( "terrain_grass_mesh_variety" ).c_str() );
                    const auto label{ variant.mMesh.GetPath().IsEmpty() ? MKT_LOC( "terrain_grass_choose_mesh" ) : eastl::string{ variant.mMesh.GetPath().GetStem() } };
                    const bool choose{ ImGui::Button( label.c_str(), ImVec2{ -ImGui::GetFrameHeight() - 4, 0 } ) };
                    if ( ImGui::IsItemHovered() && !variant.mMesh.GetPath().IsEmpty() ) {
                        ImGui::SetTooltip( "%s", variant.mMesh.GetPath().GetC_Str() );
                    }
                    filesystem::Path path{};
                    if ( ImGui::BeginDragDropTarget() ) {
                        if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_MODEL" ) } ) {
                            path = filesystem::Path{ static_cast<const char *>( payload->Data ) };
                        }
                        ImGui::EndDragDropTarget();
                    }
                    ImGui::SameLine();
                    if ( imgui::widget::IconButton( "##RemoveGrassVariety", ICON_MD_CLOSE, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
                        grass.mMeshVariants.erase( grass.mMeshVariants.begin() + index );
                        mVariantPreviews.erase( mVariantPreviews.begin() + index );
                        changed = true;
                        ImGui::PopID();
                        continue;
                    }
                    if ( choose ) {
                        path = filesystem::OpenFileDialog( { { "Model", "gltf,glb,fbx,obj" } } );
                    }
                    if ( !path.IsEmpty() ) {
                        variant.mMesh = asset::AssetRef<asset::Model>{ path };
                        variant.mMeshIndex = 0;
                        changed = true;
                    }
                    if ( preview.GetRef().GetID() != variant.mMesh.GetID() ) {
                        preview = variant.mMesh.GetID() ? asset::AssetRegistryService::Get()->Load<asset::Model>( variant.mMesh ) : asset::AssetHandle<asset::Model>{};
                    }
                    DrawTerrainRow( MKT_LOC( "terrain_grass_mesh_index" ).c_str() );
                    const auto model{ preview.GetIfReady() };
                    const int maximum{ model ? glm::max( 0, static_cast<int>( model->GetMeshNodeCount() ) - 1 ) : 8191 };
                    int meshIndex{ static_cast<int>( glm::min( variant.mMeshIndex, static_cast<core::u32>( maximum ) ) ) };
                    if ( ImGui::DragInt( "##GrassVariantIndex", &meshIndex, 1, 0, maximum ) ) {
                        variant.mMeshIndex = static_cast<core::u32>( meshIndex );
                        changed = true;
                    }
                    DrawTerrainRow( MKT_LOC( "terrain_grass_mesh_weight" ).c_str() );
                    changed |= DrawFloatProperty( "##GrassVariantWeight", &variant.mWeight, { 0.0f, 10.0f }, "%.3f", false );
                    DrawTerrainRow( MKT_LOC( "terrain_grass_mesh_height_scale" ).c_str() );
                    changed |= DrawFloatProperty( "##GrassVariantHeight", &variant.mHeightScale, { .1f, 4.0f }, "%.2f", false );
                    DrawTerrainRow( MKT_LOC( "terrain_grass_mesh_width_scale" ).c_str() );
                    changed |= DrawFloatProperty( "##GrassVariantWidth", &variant.mWidthScale, { .1f, 4.0f }, "%.2f", false );
                    if ( !preview.GetError().empty() ) {
                        ImGui::TextWrapped( "%s", preview.GetError().c_str() );
                    }
                    if ( model && variant.mMeshIndex < model->GetMeshNodeCount() ) {
                        const auto &mesh{ model->GetMeshNode( variant.mMeshIndex ).GetRenderData() };
                        if ( model->IsSkinned() || !mesh || mesh->GetIndices().size() > 8192 ) {
                            ImGui::TextWrapped( "%s", MKT_LOC( "terrain_grass_mesh_invalid" ).c_str() );
                        }
                    }
                    ImGui::PopID();
                    ++index;
                }
                DrawTerrainRow( MKT_LOC( "terrain_grass_mesh_variety" ).c_str() );
                ImGui::BeginDisabled( grass.mMeshVariants.size() >= 7 );
                if ( ImGui::Button( MKT_LOC( "terrain_grass_add_mesh" ).c_str() ) ) {
                    grass.mMeshVariants.push_back( {} );
                    changed = true;
                }
                ImGui::EndDisabled();
            }
            ImGui::EndTable();
        }
        if ( changed ) {
            landscape.SetSurfaceSettings( surface );
        }
        ImGui::TextWrapped( "%s", MKT_LOC( "terrain_grass_help" ).c_str() );
        if ( grass.mUseCustomMesh ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "terrain_grass_mesh_help" ).c_str() );
            ImGui::TextWrapped( "%s", MKT_LOC( "terrain_grass_mesh_mix_help" ).c_str() );
            if ( !mMeshPreview.GetError().empty() ) {
                ImGui::TextWrapped( "%s", mMeshPreview.GetError().c_str() );
            }
            if ( const auto model{ mMeshPreview.GetIfReady() }; model && grass.mMeshIndex < model->GetMeshNodeCount() ) {
                const auto &mesh{ model->GetMeshNode( grass.mMeshIndex ).GetRenderData() };
                if ( model->IsSkinned() || !mesh || mesh->GetIndices().size() > 8192 ) {
                    ImGui::TextWrapped( "%s", MKT_LOC( "terrain_grass_mesh_invalid" ).c_str() );
                }
            }
        }
    }
}// namespace mikoto::editor
