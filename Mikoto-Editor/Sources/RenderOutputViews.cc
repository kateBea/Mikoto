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

#include <Application/DenoiserWidgets.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Renderer/Core/RenderSystem.hh>

namespace mikoto::editor {

    // In font sizes.
    static constexpr core::f32 kComparisonWidth{ 16.0f };

    enum class RenderOutputGroup {
        eGeneral,
        eLightClusters,
        eShadows,
        eDenoiserInputs,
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
        { renderer::FinalImageType::eLevelsOfDetail, "renderer_output_levels_of_detail", "Levels of detail", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eVisibilityBuffer, "renderer_output_visibility_buffer", "Visibility buffer", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eVirtualClusters, "renderer_output_virtual_clusters", "Virtual geometry: Clusters", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eVirtualGroups, "renderer_output_virtual_groups", "Virtual geometry: Groups", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eVirtualLevels, "renderer_output_virtual_levels", "Virtual geometry: Levels of detail", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eTriangleSize, "renderer_output_triangle_size", "Triangle size", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eShadowPages, "renderer_output_shadow_pages", "Virtual shadow map: Pages", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eShadowTexels, "renderer_output_shadow_texels", "Shadow maps: Texel size", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eShadowKept, "renderer_output_shadow_kept", "Shadow maps: Drawn and kept", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eShadowTiles, "renderer_output_shadow_tiles", "Shadow maps: Lamps", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eShadingRate, "renderer_output_shading_rate", "Shading rate", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eMotion, "renderer_output_motion", "Motion", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eTextureStreaming, "renderer_output_texture_streaming", "Texture streaming", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eAmbientLight, "renderer_output_ambient_light", "Light around surfaces", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eRadianceCache, "renderer_output_radiance_cache", "Radiance cache", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eRadianceCacheState, "renderer_output_radiance_cache_state", "Radiance cache: source and age", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::ePostProcessVolumes, "fx_volume_debug", "Post-process volumes", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eOverdraw, "editor_layer_overdraw", "Mesh overdraw", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eDepthPrepass, "editor_layer_depth", "Depth", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::ePBRadiance_Output, "editor_layer_radiance", "Radiance", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eLuminance, "renderer_output_luminance", "Luminance", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eLightness, "renderer_output_lightness", "Perceived lightness", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eLightnessDifference, "renderer_output_lightness_difference", "Lightness difference", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eExposureColors, "renderer_output_exposure_colors", "Exposure in false colors", RenderOutputGroup::eGeneral },
        { renderer::FinalImageType::eDepthOfField, "renderer_output_depth_of_field", "Depth of field", RenderOutputGroup::eGeneral },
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
        { renderer::FinalImageType::eDenoiserColor, "renderer_output_noisy_hdr", "Noisy HDR", RenderOutputGroup::eDenoiserInputs },
        { renderer::FinalImageType::eDenoiserDiffuseAlbedo, "renderer_output_diffuse_albedo", "Diffuse albedo", RenderOutputGroup::eDenoiserInputs },
        { renderer::FinalImageType::eDenoiserSpecularAlbedo, "renderer_output_specular_albedo", "Specular albedo", RenderOutputGroup::eDenoiserInputs },
        { renderer::FinalImageType::eDenoiserNormalRoughness, "editor_layer_normals", "Normals", RenderOutputGroup::eDenoiserInputs },
        { renderer::FinalImageType::eDenoiserDepth, "editor_layer_depth", "Depth", RenderOutputGroup::eDenoiserInputs },
        { renderer::FinalImageType::eDenoiserMotion, "renderer_output_motion_vectors", "Motion vectors", RenderOutputGroup::eDenoiserInputs },
        { renderer::FinalImageType::eDenoiserRoughness, "renderer_output_roughness", "Roughness", RenderOutputGroup::eDenoiserInputs },
        { renderer::FinalImageType::eDenoiserValidation, "renderer_output_validation", "Validation", RenderOutputGroup::eNrdPreview },
    };

    // Guide images repeat general labels ( Normals, Depth ): their group names them apart.
    static auto GetAgentName( const RenderOutputChoice &choice ) -> eastl::string {
        switch ( choice.mGroup ) {
            case RenderOutputGroup::eDenoiserInputs: return eastl::string{ "Denoiser inputs: " } + choice.mFallback;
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

    auto GetRenderOutputName( const renderer::ISceneRenderer &renderer ) -> eastl::string {
        const auto settings{ renderer.GetSettings() };
        const auto type{ settings.mView.mFinalImage };
        for ( const auto &choice: kRenderOutputChoices ) {
            if ( choice.mType == type ) {
                return MKT_LOC( choice.mKey );
            }
        }
        return MKT_LOC( "editor_layer_default" );
    }

    auto DrawRenderOutputChoices( renderer::ISceneRenderer &renderer, renderer::rhi::TextureHandle &composition ) -> void {
        auto settings{ renderer.GetSettings() };
        auto &denoiser{ settings.mDenoiser };
        const auto *device{ renderer::RenderSystem::Get()->GetGpuDevice() };
        const bool rayTracing{ device->IsFeatureSupported( renderer::rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
                               device->IsFeatureRequested( renderer::rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) };
        const bool meshShaders{ device->IsFeatureRequested( renderer::rhi::GpuFeatureSupportFlagsBits::MeshShaders ) &&
            device->IsFeatureSupported( renderer::rhi::GpuFeatureSupportFlagsBits::MeshShaders ) };
        const bool denoiserInputs{ settings.mRayTracing.mPathTracingEnabled };
        const bool nrdPreview{ MIKOTO_ENABLE_NRD && denoiser.Uses( renderer::DenoiserBackend::eNrd ) && GetDiagnostics( renderer ).IsDenoiserActive() };
        const bool visibilityBuffer{ !settings.mRayTracing.mPathTracingEnabled };
        const bool motion{ !settings.mRayTracing.mPathTracingEnabled && ( settings.mQuality.mAntiAliasing == renderer::AntiAliasing::eTemporal ||
                                                                          settings.mQuality.mAntiAliasing == renderer::AntiAliasing::eDlaa || settings.mMotionBlur.mEnabled ) };
        const bool depthOfField{ GetDiagnostics( renderer ).GetFocus().has_value() };
        const bool ambientLight{ visibilityBuffer && settings.mRayTracing.mIndirectLighting != renderer::IndirectLighting::eEnvironment };
        const bool radianceCache{ visibilityBuffer && rayTracing && ( settings.mRayTracing.mReflectionsEnabled ||
                                                                      settings.mRayTracing.mIndirectLighting == renderer::IndirectLighting::eRayTraced ) };
        const bool clusters{ visibilityBuffer && meshShaders && settings.mVirtualGeometryEnabled && renderer::GetShadingPath( settings ) == renderer::ShadingPath::eDeferred };
        const bool shadowPages{ visibilityBuffer && settings.mShadowMethod == renderer::ShadowMethod::eVirtual };
        const auto isClusterView{ []( const renderer::FinalImageType type ) {
            return type >= renderer::FinalImageType::eVirtualClusters && type <= renderer::FinalImageType::eVirtualLevels;
        } };
        const auto isCacheView{ []( const renderer::FinalImageType type ) {
            return type == renderer::FinalImageType::eRadianceCache || type == renderer::FinalImageType::eRadianceCacheState;
        } };
        RenderOutputGroup group{};
        for ( const auto &choice: kRenderOutputChoices ) {
            if ( group != choice.mGroup ) {
                group = choice.mGroup;
                if ( group == RenderOutputGroup::eDenoiserInputs ) {
                    ImGui::SeparatorText( MKT_LOC( "renderer_output_dlss_inputs" ).c_str() );
                }
                else if ( group == RenderOutputGroup::eNrdPreview ) {
                    ImGui::SeparatorText( MKT_LOC( "renderer_output_nrd_preview" ).c_str() );
                }
                else {
                    ImGui::Separator();
                }
            }

            const bool available{ ( choice.mGroup != RenderOutputGroup::eDenoiserInputs || denoiserInputs ) &&
                                  ( choice.mGroup != RenderOutputGroup::eNrdPreview || nrdPreview ) &&
                                  ( choice.mType != renderer::FinalImageType::eMeshlets || meshShaders ) &&
                                  ( choice.mType != renderer::FinalImageType::eVisibilityBuffer || visibilityBuffer ) &&
                                  ( choice.mType != renderer::FinalImageType::eTextureStreaming || visibilityBuffer ) &&
                                  ( choice.mType != renderer::FinalImageType::eTriangleSize || visibilityBuffer ) &&
                                  ( !isClusterView( choice.mType ) || clusters ) &&
                                  ( choice.mType != renderer::FinalImageType::eShadowPages || shadowPages ) &&
                                  ( choice.mType != renderer::FinalImageType::eAmbientLight || ambientLight ) &&
                                  ( !isCacheView( choice.mType ) || radianceCache ) &&
                                  ( choice.mType != renderer::FinalImageType::eMotion || motion ) &&
                                  ( choice.mType != renderer::FinalImageType::eDepthOfField || depthOfField ) &&
                                  ( choice.mType != renderer::FinalImageType::eRayTracedAmbientOcclusion || rayTracing ) };
            // Normals/Depth occur both in the GBuffer and RR guide sections. Use
            // the output enum as the ID in every popup, independently of its label.
            ImGui::PushID( core::as<int>( choice.mType ) );
            ImGui::BeginDisabled( !available );
            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( choice.mKey, choice.mFallback ).c_str(), nullptr,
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
            else if ( choice.mType == renderer::FinalImageType::eLevelsOfDetail ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_levels_of_detail_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eVisibilityBuffer ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_visibility_buffer_help" ).c_str() );
            }
            else if ( isClusterView( choice.mType ) ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_virtual_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eTriangleSize ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_triangle_size_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eShadowPages ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_shadow_pages_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eShadowTexels ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_shadow_texels_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eShadowKept ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_shadow_kept_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eShadingRate ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_shading_rate_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eShadowTiles ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_shadow_tiles_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eTextureStreaming ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_texture_streaming_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eAmbientLight ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_ambient_light_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eRadianceCache ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_radiance_cache_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eRadianceCacheState ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_radiance_cache_state_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eMotion ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_motion_help" ).c_str() );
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
            else if ( choice.mType == renderer::FinalImageType::eExposureColors ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_exposure_colors_help" ).c_str() );
            }
            else if ( choice.mType == renderer::FinalImageType::eDepthOfField ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_depth_of_field_help" ).c_str() );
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
            ImGui::EndDisabled();
            ImGui::PopID();
        }

        bool changed{};
        ImGui::BeginDisabled( !denoiser.mEnabled );

        if ( imgui::widget::BeginMenu( MKT_LOC( "denoiser_compare" ).c_str() ) ) {
            ImGui::SetNextItemWidth( ImGui::GetFontSize() * kComparisonWidth );
            changed |= DrawDenoiserComparisonChoice( denoiser );
            ImGui::EndMenu();
        }

        ImGui::EndDisabled();
        if ( changed ) {
            settings.mView.mFinalImage = renderer::FinalImageType::eTonemap_Output;
            renderer.ApplySettings( settings );
            composition = renderer.GetFinalImage();
        }
    }

}// namespace mikoto::editor
