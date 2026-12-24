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

#include <Application/PropertyWidgets.hh>
#include <Application/RenderOutputViews.hh>
#include <Application/RendererTools.hh>

#include <Core/Core.hh>
#include <Text/LocalizationService.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Renderer/Core/RenderSystem.hh>

namespace mikoto::editor {

    enum class RenderOutputGroup {
        eGeneral,
        eLightClusters,
        eShadows,
        eDlssInputs,
        eNrdPreview
    };

    struct RenderOutputChoice {
        renderer::FinalImageType mType{};
        const char *mKey{};
        const char *mFallback{};
        RenderOutputGroup mGroup{};
    };

    static constexpr RenderOutputChoice kRenderOutputChoices[]{
        { renderer::FinalImageType::eSsao, "editor_layer_ssao", "Screen-space AO", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eRayTracedAmbientOcclusion, "renderer_ray_traced_ao", "Ray-traced AO (PBRT)", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::ePostProcessBeforeToneMapping, "post_process_debug_before", "Post-process before tone mapping", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::ePostProcessAfterToneMapping, "post_process_debug_after", "Post-process after tone mapping", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eGBuffer_Color, "editor_layer_color", "Color", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eGBuffer_Emissive, "editor_layer_emission", "Emission", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eGBuffer_Normals, "editor_layer_normals", "Normals", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eGBuffer_Position, "editor_layer_positions", "Positions", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eWireframe, "editor_layer_wireframe", "Wireframe", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eMeshlets, "renderer_output_meshlets", "Meshlets (mesh shader)", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eMeshletsIndexed, "renderer_output_meshlets_indexed", "Meshlets (indexed reference)", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eVisibilityBuffer, "renderer_output_visibility_buffer", "Visibility buffer", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::ePostProcessVolumes, "fx_volume_debug", "Post-process volumes", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eOverdraw, "editor_layer_overdraw", "Mesh overdraw", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eDepthPrepass, "editor_layer_depth", "Depth", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::ePBRadiance_Output, "editor_layer_radiance", "Radiance", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eLuminance, "renderer_output_luminance", "Luminance", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eLightness, "renderer_output_lightness", "Perceived lightness", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eLightnessDifference, "renderer_output_lightness_difference", "Lightness difference", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eTonemap_Output, "editor_layer_default", "Default", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eClusterHeatmap, "editor_layer_light_clusters_heatmap", "Light clusters: Heatmap", RenderOutputGroup::eLightClusters },
        { renderer::FinalImageType::eClusterGrid, "editor_layer_light_clusters_grid", "Light clusters: Grid", RenderOutputGroup::eLightClusters },
        { renderer::FinalImageType::eClusterHeatmapOverlay, "editor_layer_light_clusters_overlay", "Light clusters: Overlay", RenderOutputGroup::eLightClusters },
        { renderer::FinalImageType::eDecalClusterHeatmap, "editor_layer_decal_clusters_heatmap", "Decal clusters: Heatmap", RenderOutputGroup::eLightClusters },
        { renderer::FinalImageType::eDecalClusterHeatmapOverlay, "editor_layer_decal_clusters_overlay", "Decal clusters: Overlay", RenderOutputGroup::eLightClusters },
        { renderer::FinalImageType::eLightContribution, "editor_layer_light_contribution_heatmap", "Light contribution: Heatmap", RenderOutputGroup::eLightClusters },
        { renderer::FinalImageType::eLightContributionOverlay, "editor_layer_light_contribution_overlay", "Light contribution: Overlay", RenderOutputGroup::eLightClusters },
        { renderer::FinalImageType::eReflectionProbes, "renderer_output_reflection_probes", "Reflection probes: Reflections", RenderOutputGroup::eLightClusters },
        { renderer::FinalImageType::eReflectionProbeCoverage, "renderer_output_reflection_probe_coverage", "Reflection probes: Coverage", RenderOutputGroup::eLightClusters },
        { renderer::FinalImageType::eShadowPath, "editor_layer_shadow_path", "Shadow path", RenderOutputGroup::eShadows },
        { renderer::FinalImageType::eDlssNoisyColor, "renderer_output_noisy_hdr", "Noisy HDR", RenderOutputGroup::eDlssInputs },
        { renderer::FinalImageType::eDlssDiffuseAlbedo, "renderer_output_diffuse_albedo", "Diffuse albedo", RenderOutputGroup::eDlssInputs },
        { renderer::FinalImageType::eDlssSpecularAlbedo, "renderer_output_specular_albedo", "Specular albedo", RenderOutputGroup::eDlssInputs },
        { renderer::FinalImageType::eDlssNormalRoughness, "editor_layer_normals", "Normals", RenderOutputGroup::eDlssInputs },
        { renderer::FinalImageType::eDlssDepth, "editor_layer_depth", "Depth", RenderOutputGroup::eDlssInputs },
        { renderer::FinalImageType::eDlssMotion, "renderer_output_motion_vectors", "Motion vectors", RenderOutputGroup::eDlssInputs },
        { renderer::FinalImageType::eDlssRoughness, "renderer_output_roughness", "Roughness", RenderOutputGroup::eDlssInputs },
        { renderer::FinalImageType::eDenoiserValidation, "renderer_output_validation", "Validation", RenderOutputGroup::eNrdPreview },
    };

    // Shadow path legend: the tints PBR_Shading_Frag multiplies into the image
    // ( kShadowPath*Color there ), fast path first.
    struct ShadowPathLegendEntry {
        ImVec4 mColor{};
        const char *mKey{};
    };

    static constexpr ShadowPathLegendEntry kShadowPathLegend[]{
        { ImVec4{ 0.15f, 0.85f, 0.25f, 1.0f }, "editor_layer_shadow_path_image" },
        { ImVec4{ 0.95f, 0.85f, 0.1f, 1.0f }, "editor_layer_shadow_path_near_miss" },
        { ImVec4{ 0.95f, 0.15f, 0.1f, 1.0f }, "editor_layer_shadow_path_nearer" },
        { ImVec4{ 0.85f, 0.2f, 0.9f, 1.0f }, "editor_layer_shadow_path_missing" },
        { ImVec4{ 0.1f, 0.9f, 0.95f, 1.0f }, "editor_layer_shadow_path_outside" },
        { ImVec4{ 0.2f, 0.35f, 1.0f, 1.0f }, "editor_layer_shadow_path_soft_off" },
        { ImVec4{ 1.0f, 1.0f, 1.0f, 1.0f }, "editor_layer_shadow_path_not_camera" },
        { ImVec4{ 0.15f, 0.15f, 0.15f, 1.0f }, "editor_layer_shadow_path_none" },
    };

    // What the view shows, then one swatch per colour, each swatch a text line high.
    static auto DrawShadowPathLegend() -> void {
        ImGui::TextWrapped( "%s", MKT_LOC( "editor_layer_shadow_path_help" ).c_str() );
        ImGui::Spacing();

        constexpr ImGuiColorEditFlags swatchFlags{ ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker | ImGuiColorEditFlags_NoDragDrop };
        const float swatch{ ImGui::GetTextLineHeight() };

        for ( const auto &entry: kShadowPathLegend ) {
            ImGui::PushID( entry.mKey );
            ImGui::ColorButton( "##Swatch", entry.mColor, swatchFlags, ImVec2{ swatch, swatch } );
            ImGui::SameLine();
            ImGui::TextUnformatted( MKT_LOC( entry.mKey ).c_str() );
            ImGui::PopID();
        }
    }

    auto DrawRenderOutputLegend( const renderer::ISceneRenderer &renderer ) -> void {
        if ( renderer.GetSettings().mView.mFinalImage == renderer::FinalImageType::eShadowPath ) {
            DrawShadowPathLegend();
        }
    }

    // Guide images repeat general labels ( Normals, Depth ): their group names them apart.
    static auto GetAgentName( const RenderOutputChoice &choice ) -> eastl::string {
        switch ( choice.mGroup ) {
            case RenderOutputGroup::eDlssInputs: return eastl::string{ "DLSS inputs: " } + choice.mFallback;
            case RenderOutputGroup::eNrdPreview: return eastl::string{ "Denoiser: " } + choice.mFallback;
            default: return choice.mFallback;
        }
    }

    auto GetRenderOutputNames() -> eastl::vector<eastl::string> {
        eastl::vector<eastl::string> names{};

        for ( const auto &choice: kRenderOutputChoices ) {
            names.push_back( GetAgentName( choice ) );
        }

        return names;
    }

    auto SetRenderOutput( renderer::ISceneRenderer &renderer, renderer::rhi::TextureHandle &composition, const eastl::string_view name ) -> bool {
        for ( const auto &choice: kRenderOutputChoices ) {
            if ( GetAgentName( choice ) == name ) {
                auto settings{ renderer.GetSettings() };
                settings.mView.mFinalImage = choice.mType;
                renderer.ApplySettings( settings );
                composition = renderer.GetFinalImage();
                return true;
            }
        }

        return false;
    }

    auto GetRenderOutputLabel( const renderer::ISceneRenderer &renderer ) -> eastl::string {
        const auto settings{ renderer.GetSettings() };
        const auto type{ settings.mView.mFinalImage };
        const auto &denoiser{ settings.mDenoiser };
        if ( type == renderer::FinalImageType::eTonemap_Output && denoiser.mBackend == renderer::DenoiserBackend::eNrd &&
             GetDiagnostics( renderer ).IsDenoiserActive() && denoiser.mSplitScreen > 0 ) {
            return imgui::widget::LocalizedLabel( "renderer_output_raw_filtered_split", "Raw / filtered split" );
        }
        for ( const auto &choice: kRenderOutputChoices ) {
            if ( choice.mType == type ) {
                return imgui::widget::LocalizedLabel( choice.mKey, choice.mFallback );
            }
        }
        return imgui::widget::LocalizedLabel( "editor_layer_default", "Default" );
    }

    auto DrawRenderOutputChoices( renderer::ISceneRenderer &renderer, renderer::rhi::TextureHandle &composition ) -> void {
        auto settings{ renderer.GetSettings() };
        auto &denoiser{ settings.mDenoiser };
        const auto *device{ renderer::RenderSystem::Get()->GetGpuDevice() };
        const bool rayTracing{ device->IsFeatureSupported( renderer::rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
                               device->IsFeatureRequested( renderer::rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) };
        const bool meshShaders{ device->IsFeatureRequested( renderer::rhi::GpuFeatureSupportFlagsBits::MeshShaders ) &&
            device->IsFeatureSupported( renderer::rhi::GpuFeatureSupportFlagsBits::MeshShaders ) };
        const bool dlssInputs{ MIKOTO_ENABLE_DLSS && settings.mRayTracing.mPathTracingEnabled };
        const bool nrdPreview{ MIKOTO_ENABLE_NRD && denoiser.mBackend == renderer::DenoiserBackend::eNrd && GetDiagnostics( renderer ).IsDenoiserActive() };
        const bool visibilityBuffer{ settings.mVisibilityBufferEnabled && !settings.mRayTracing.mPathTracingEnabled };
        RenderOutputGroup group{};
        for ( const auto &choice: kRenderOutputChoices ) {
            if ( group != choice.mGroup ) {
                group = choice.mGroup;
                if ( group == RenderOutputGroup::eDlssInputs ) {
                    ImGui::SeparatorText( MKT_LOC( "renderer_output_dlss_inputs" ).c_str() );
                }
                else if ( group == RenderOutputGroup::eNrdPreview ) {
                    ImGui::SeparatorText( MKT_LOC( "renderer_output_nrd_preview" ).c_str() );
                }
                else {
                    ImGui::Separator();
                }
            }

            const bool available{ ( choice.mGroup != RenderOutputGroup::eDlssInputs || dlssInputs ) &&
                                  ( choice.mGroup != RenderOutputGroup::eNrdPreview || nrdPreview ) &&
                                  ( choice.mType != renderer::FinalImageType::eMeshlets || meshShaders ) &&
                                  ( choice.mType != renderer::FinalImageType::eVisibilityBuffer || visibilityBuffer ) &&
                                  ( choice.mType != renderer::FinalImageType::eRayTracedAmbientOcclusion || rayTracing ) };
            // Normals/Depth occur both in the GBuffer and RR guide sections. Use
            // the output enum as the ID in every popup, independently of its label.
            ImGui::PushID( core::as<int>( choice.mType ) );
            ImGui::BeginDisabled( !available );
            if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( choice.mKey, choice.mFallback ).c_str(), nullptr,
                     settings.mView.mFinalImage == choice.mType ) ) {
                settings.mView.mFinalImage = choice.mType;
                renderer.ApplySettings( settings );
                composition = renderer.GetFinalImage();
            }
            if ( choice.mType == renderer::FinalImageType::ePostProcessVolumes ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "fx_volume_debug_help" ).c_str() );
            }
            if ( choice.mType == renderer::FinalImageType::eMeshlets || choice.mType == renderer::FinalImageType::eMeshletsIndexed ) {
                imgui::widget::ItemTooltip( MKT_LOC( "renderer_output_meshlets_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eVisibilityBuffer ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_visibility_buffer_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eLuminance ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_luminance_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eLightness ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_lightness_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eLightnessDifference ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_lightness_difference_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eOverdraw ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_overdraw_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eClusterHeatmap ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_lights_per_cluster_at_the_visible_surface_blue_0_green" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eClusterGrid ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_light_clusters_grid_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eClusterHeatmapOverlay ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_blend_the_cluster_heatmap_over_the_final_image_uses_opaque" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eDecalClusterHeatmap || choice.mType == renderer::FinalImageType::eDecalClusterHeatmapOverlay ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_decal_clusters_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eLightContribution || choice.mType == renderer::FinalImageType::eLightContributionOverlay ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_light_contribution_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eReflectionProbes ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_reflection_probes_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eReflectionProbeCoverage ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_reflection_probe_coverage_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eShadowPath && imgui::widget::BeginItemTooltip() ) {
                DrawShadowPathLegend();
                imgui::widget::EndItemTooltip();
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }

        bool changed{};
        ImGui::BeginDisabled( !nrdPreview );
        if ( ImGui::MenuItem( MKT_LOC( "renderer_output_raw_filtered_split" ).c_str(), nullptr, denoiser.mSplitScreen > 0 ) ) {
            denoiser.mSplitScreen = denoiser.mSplitScreen > 0 ? 0.0f : 0.5f;
            changed = true;
        }
        if ( denoiser.mSplitScreen > 0 ) {
            changed |= ImGui::SliderFloat( InlineLabel( MKT_LOC( "renderer_output_split_position" ), ImGui::CalcItemWidth() ).c_str(), &denoiser.mSplitScreen, 0.0f, 1.0f, "%.2f" );
        }
        ImGui::EndDisabled();
        if ( changed ) {
            settings.mView.mFinalImage = renderer::FinalImageType::eTonemap_Output;
            renderer.ApplySettings( settings );
            composition = renderer.GetFinalImage();
        }
    }

}// namespace mikoto::editor
