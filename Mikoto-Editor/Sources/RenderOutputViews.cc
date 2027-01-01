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

#include <Graphics/Core/RenderSystem.hh>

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
        graphics::FinalImageType mType{};
        const char *mKey{};
        const char *mFallback{};
        RenderOutputGroup mGroup{};
    };

    static constexpr RenderOutputChoice kRenderOutputChoices[]{
        { graphics::FinalImageType::eSsao, "editor_layer_ssao", "Screen-space AO", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eRayTracedAmbientOcclusion, "renderer_ray_traced_ao", "Ray-traced AO (PBRT)", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::ePostProcessBeforeToneMapping, "post_process_debug_before", "Post-process before tone mapping", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::ePostProcessAfterToneMapping, "post_process_debug_after", "Post-process after tone mapping", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eGBuffer_Color, "editor_layer_color", "Color", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eGBuffer_Emissive, "editor_layer_emission", "Emission", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eGBuffer_Normals, "editor_layer_normals", "Normals", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eGBuffer_Position, "editor_layer_positions", "Positions", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eWireframe, "editor_layer_wireframe", "Wireframe", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eMeshlets, "renderer_output_meshlets", "Meshlets (mesh shader)", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eMeshletsIndexed, "renderer_output_meshlets_indexed", "Meshlets (indexed reference)", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eLevelsOfDetail, "renderer_output_levels_of_detail", "Levels of detail", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eVisibilityBuffer, "renderer_output_visibility_buffer", "Visibility buffer", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eVirtualClusters, "renderer_output_virtual_clusters", "Virtual geometry: Clusters", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eVirtualGroups, "renderer_output_virtual_groups", "Virtual geometry: Groups", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eVirtualLevels, "renderer_output_virtual_levels", "Virtual geometry: Levels of detail", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eTriangleSize, "renderer_output_triangle_size", "Triangle size", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eShadowPages, "renderer_output_shadow_pages", "Virtual shadow map: Pages", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eShadowTexels, "renderer_output_shadow_texels", "Shadow maps: Texel size", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eShadowKept, "renderer_output_shadow_kept", "Shadow maps: Drawn and kept", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eShadowTiles, "renderer_output_shadow_tiles", "Shadow maps: Lamps", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eShadingRate, "renderer_output_shading_rate", "Shading rate", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eMotion, "renderer_output_motion", "Motion", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eTextureStreaming, "renderer_output_texture_streaming", "Texture streaming", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eAmbientLight, "renderer_output_ambient_light", "Light around surfaces", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eRadianceCache, "renderer_output_radiance_cache", "Radiance cache", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eRadianceCacheState, "renderer_output_radiance_cache_state", "Radiance cache: source and age", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::ePostProcessVolumes, "fx_volume_debug", "Post-process volumes", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eOverdraw, "editor_layer_overdraw", "Mesh overdraw", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eDepthPrepass, "editor_layer_depth", "Depth", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::ePBRadiance_Output, "editor_layer_radiance", "Radiance", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eLuminance, "renderer_output_luminance", "Luminance", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eLightness, "renderer_output_lightness", "Perceived lightness", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eLightnessDifference, "renderer_output_lightness_difference", "Lightness difference", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eExposureColors, "renderer_output_exposure_colors", "Exposure in false colors", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eDepthOfField, "renderer_output_depth_of_field", "Depth of field", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eTonemap_Output, "editor_layer_default", "Default", RenderOutputGroup::eGeneral },
        { graphics::FinalImageType::eClusterHeatmap, "editor_layer_light_clusters_heatmap", "Light clusters: Heatmap", RenderOutputGroup::eLightClusters },
        { graphics::FinalImageType::eClusterGrid, "editor_layer_light_clusters_grid", "Light clusters: Grid", RenderOutputGroup::eLightClusters },
        { graphics::FinalImageType::eClusterHeatmapOverlay, "editor_layer_light_clusters_overlay", "Light clusters: Overlay", RenderOutputGroup::eLightClusters },
        { graphics::FinalImageType::eDecalClusterHeatmap, "editor_layer_decal_clusters_heatmap", "Decal clusters: Heatmap", RenderOutputGroup::eLightClusters },
        { graphics::FinalImageType::eDecalClusterHeatmapOverlay, "editor_layer_decal_clusters_overlay", "Decal clusters: Overlay", RenderOutputGroup::eLightClusters },
        { graphics::FinalImageType::eLightContribution, "editor_layer_light_contribution_heatmap", "Light contribution: Heatmap", RenderOutputGroup::eLightClusters },
        { graphics::FinalImageType::eLightContributionOverlay, "editor_layer_light_contribution_overlay", "Light contribution: Overlay", RenderOutputGroup::eLightClusters },
        { graphics::FinalImageType::eReflectionProbes, "renderer_output_reflection_probes", "Reflection probes: Reflections", RenderOutputGroup::eLightClusters },
        { graphics::FinalImageType::eReflectionProbeCoverage, "renderer_output_reflection_probe_coverage", "Reflection probes: Coverage", RenderOutputGroup::eLightClusters },
        { graphics::FinalImageType::eDenoiserColor, "renderer_output_noisy_hdr", "Noisy HDR", RenderOutputGroup::eDenoiserInputs },
        { graphics::FinalImageType::eDenoiserDiffuseAlbedo, "renderer_output_diffuse_albedo", "Diffuse albedo", RenderOutputGroup::eDenoiserInputs },
        { graphics::FinalImageType::eDenoiserSpecularAlbedo, "renderer_output_specular_albedo", "Specular albedo", RenderOutputGroup::eDenoiserInputs },
        { graphics::FinalImageType::eDenoiserNormalRoughness, "editor_layer_normals", "Normals", RenderOutputGroup::eDenoiserInputs },
        { graphics::FinalImageType::eDenoiserDepth, "editor_layer_depth", "Depth", RenderOutputGroup::eDenoiserInputs },
        { graphics::FinalImageType::eDenoiserMotion, "renderer_output_motion_vectors", "Motion vectors", RenderOutputGroup::eDenoiserInputs },
        { graphics::FinalImageType::eDenoiserRoughness, "renderer_output_roughness", "Roughness", RenderOutputGroup::eDenoiserInputs },
        { graphics::FinalImageType::eDenoiserValidation, "renderer_output_validation", "Validation", RenderOutputGroup::eNrdPreview },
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

    auto SetRenderOutput( graphics::ISceneRenderer &renderer, rhi::TextureHandle &composition, const eastl::string_view name ) -> bool {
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

    auto GetRenderOutputName( const graphics::ISceneRenderer &renderer ) -> eastl::string {
        const auto settings{ renderer.GetSettings() };
        const auto type{ settings.mView.mFinalImage };
        for ( const auto &choice: kRenderOutputChoices ) {
            if ( choice.mType == type ) {
                return MKT_LOC( choice.mKey );
            }
        }
        return MKT_LOC( "editor_layer_default" );
    }

    auto DrawRenderOutputChoices( graphics::ISceneRenderer &renderer, rhi::TextureHandle &composition ) -> void {
        auto settings{ renderer.GetSettings() };
        auto &denoiser{ settings.mDenoiser };
        const auto *device{ graphics::RenderSystem::Get()->GetGpuDevice() };
        const bool rayTracing{ device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
                               device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) };
        const bool meshShaders{ device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::MeshShaders ) &&
            device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::MeshShaders ) };
        const bool denoiserInputs{ settings.mRayTracing.mPathTracingEnabled };
        const bool nrdPreview{ MIKOTO_ENABLE_NRD && denoiser.Uses( graphics::DenoiserBackend::eNrd ) && ReadStatistics( renderer ).mIsDenoiserActive };
        const bool visibilityBuffer{ !settings.mRayTracing.mPathTracingEnabled };
        const bool motion{ !settings.mRayTracing.mPathTracingEnabled && ( settings.mQuality.mAntiAliasing == graphics::AntiAliasing::eTemporal ||
                                                                          settings.mQuality.mAntiAliasing == graphics::AntiAliasing::eDlaa || settings.mMotionBlur.mEnabled ) };
        const bool depthOfField{ ReadStatistics( renderer ).mFocus.has_value() };
        const bool ambientLight{ visibilityBuffer && settings.mRayTracing.mIndirectLighting != graphics::IndirectLighting::eEnvironment };
        const bool radianceCache{ visibilityBuffer && rayTracing && ( settings.mRayTracing.mReflectionsEnabled ||
                                                                      settings.mRayTracing.mIndirectLighting == graphics::IndirectLighting::eRayTraced ) };
        const bool clusters{ visibilityBuffer && meshShaders && settings.mVirtualGeometryEnabled && graphics::GetShadingPath( settings ) == graphics::ShadingPath::eDeferred };
        const bool shadowPages{ visibilityBuffer && settings.mShadowMethod == graphics::ShadowMethod::eVirtual };
        const auto isClusterView{ []( const graphics::FinalImageType type ) {
            return type >= graphics::FinalImageType::eVirtualClusters && type <= graphics::FinalImageType::eVirtualLevels;
        } };
        const auto isCacheView{ []( const graphics::FinalImageType type ) {
            return type == graphics::FinalImageType::eRadianceCache || type == graphics::FinalImageType::eRadianceCacheState;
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
                                  ( choice.mType != graphics::FinalImageType::eMeshlets || meshShaders ) &&
                                  ( choice.mType != graphics::FinalImageType::eVisibilityBuffer || visibilityBuffer ) &&
                                  ( choice.mType != graphics::FinalImageType::eTextureStreaming || visibilityBuffer ) &&
                                  ( choice.mType != graphics::FinalImageType::eTriangleSize || visibilityBuffer ) &&
                                  ( !isClusterView( choice.mType ) || clusters ) &&
                                  ( choice.mType != graphics::FinalImageType::eShadowPages || shadowPages ) &&
                                  ( choice.mType != graphics::FinalImageType::eAmbientLight || ambientLight ) &&
                                  ( !isCacheView( choice.mType ) || radianceCache ) &&
                                  ( choice.mType != graphics::FinalImageType::eMotion || motion ) &&
                                  ( choice.mType != graphics::FinalImageType::eDepthOfField || depthOfField ) &&
                                  ( choice.mType != graphics::FinalImageType::eRayTracedAmbientOcclusion || rayTracing ) };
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
            if ( choice.mType == graphics::FinalImageType::ePostProcessVolumes ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "fx_volume_debug_help" ).c_str() );
            }
            if ( choice.mType == graphics::FinalImageType::eMeshlets || choice.mType == graphics::FinalImageType::eMeshletsIndexed ) {
                imgui::widget::ItemTooltip( MKT_LOC( "renderer_output_meshlets_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eLevelsOfDetail ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_levels_of_detail_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eVisibilityBuffer ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_visibility_buffer_help" ).c_str() );
            }
            else if ( isClusterView( choice.mType ) ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_virtual_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eTriangleSize ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_triangle_size_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eShadowPages ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_shadow_pages_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eShadowTexels ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_shadow_texels_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eShadowKept ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_shadow_kept_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eShadingRate ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_shading_rate_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eShadowTiles ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_shadow_tiles_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eTextureStreaming ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_texture_streaming_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eAmbientLight ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_ambient_light_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eRadianceCache ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_radiance_cache_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eRadianceCacheState ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_radiance_cache_state_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eMotion ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_motion_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eLuminance ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_luminance_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eLightness ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_lightness_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eLightnessDifference ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_lightness_difference_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eExposureColors ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_exposure_colors_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eDepthOfField ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_depth_of_field_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eOverdraw ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_overdraw_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eClusterHeatmap ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_lights_per_cluster_at_the_visible_surface_blue_0_green" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eClusterGrid ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_light_clusters_grid_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eClusterHeatmapOverlay ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_blend_the_cluster_heatmap_over_the_final_image_uses_opaque" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eDecalClusterHeatmap || choice.mType == graphics::FinalImageType::eDecalClusterHeatmapOverlay ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_decal_clusters_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eLightContribution || choice.mType == graphics::FinalImageType::eLightContributionOverlay ) {
                imgui::widget::ItemTooltip( MKT_LOC( "editor_layer_light_contribution_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eReflectionProbes ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_output_reflection_probes_help" ).c_str() );
            }
            else if ( choice.mType == graphics::FinalImageType::eReflectionProbeCoverage ) {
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
            settings.mView.mFinalImage = graphics::FinalImageType::eTonemap_Output;
            renderer.ApplySettings( settings );
            composition = renderer.GetFinalImage();
        }
    }

}// namespace mikoto::editor
