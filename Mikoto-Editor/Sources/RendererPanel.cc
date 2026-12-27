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

#include <type_traits>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/memory.h>

#include <Application/DenoiserWidgets.hh>
#include <Application/MaterialProperties.hh>
#include <Application/ProjectCreationDialog.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/RenderOutputViews.hh>
#include <Application/RendererRows.hh>
#include <Application/RendererTools.hh>

#include <Core/Core.hh>
#include <Text/LocalizationService.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Engine/RuntimeConsole.hh>
#include <Core/TimeService.hh>
#include <Core/Types.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/GraphEditor.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Application/EditorState.hh>
#include <Application/SettingsUndo.hh>
#include <Application/SceneUndo.hh>

#include <Memory/Allocator.hh>

#include <Panels/RendererPanel.hh>

#include <Renderer/Core/LightUnits.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/OutlineSet.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/SunShadowModule.hh>
#include <Renderer/RayTracing/RayScenePartitions.hh>
#include <Renderer/RayTracing/RayTracing.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/VirtualGeometry/VirtualRayGeometry.hh>

#include <Text/Utility.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    static constexpr ImVec4 kRenderStateErrorColor{ 1.0f, 0.45f, 0.4f, 1.0f };

    // HDR10 output's sliders: reference white from dim SDR to bright, peaks from entry HDR to mastering.
    static constexpr core::f32 kFireflyClampDragSpeed{ 100.0f };
    static constexpr core::f32 kShadowCatcherDragSpeed{ 0.01f };
    static constexpr core::f32 kMinPaperWhiteNits{ 80.0f };
    static constexpr core::f32 kMaxPaperWhiteNits{ 500.0f };
    static constexpr core::f32 kMinPeakNits{ 400.0f };
    static constexpr core::f32 kMaxPeakNits{ 4000.0f };

    // The info overlay's rows as the panel shows them: the title, then each section under its
    // heading as a striped table, the label left and the value right ( accented values coloured ).
    static constexpr eastl::array<const char *, 3> kIndirectMethodKeys{ "renderer_indirect_method_sky", "renderer_indirect_method_probes", "renderer_indirect_method_rays" };
    static constexpr eastl::array<const char *, 3> kIndirectMethodHelpKeys{ "renderer_indirect_method_sky_help", "renderer_indirect_method_probes_help", "renderer_indirect_method_rays_help" };
    static constexpr eastl::array<const char *, 3> kIndirectQualityKeys{ "renderer_indirect_quality_fast", "renderer_indirect_quality_balanced", "renderer_indirect_quality_best" };
    static constexpr eastl::array<const char *, 3> kIndirectQualityHelpKeys{ "renderer_indirect_quality_fast_help", "renderer_indirect_quality_balanced_help", "renderer_indirect_quality_best_help" };

    // A list over an enum whose values are the places of @p keys, with a line of help for each.
    template<typename Enum>
    static auto DrawExplainedChoice( const char *id, Enum &value, const eastl::span<const char *const> keys, const eastl::span<const char *const> help, const eastl::span<const bool> isAvailable ) -> bool {
        const auto current{ static_cast<core::usize>( value ) };
        bool isChanged{};

        if ( !ImGui::BeginCombo( id, MKT_LOC( keys[current] ).c_str() ) ) {
            imgui::widget::ItemTooltip( "%s", MKT_LOC( help[current] ).c_str() );
            return false;
        }

        for ( core::usize index{}; index < keys.size(); ++index ) {
            ImGui::BeginDisabled( !isAvailable[index] );

            if ( ImGui::Selectable( MKT_LOC( keys[index] ).c_str(), index == current ) ) {
                isChanged = index != current;
                value = static_cast<Enum>( index );
            }

            ImGui::EndDisabled();
            imgui::widget::ItemTooltip( "%s", MKT_LOC( help[index] ).c_str() );
        }

        ImGui::EndCombo();
        return isChanged;
    }

    static auto DrawIndirectMethod( renderer::IndirectLighting &method, const bool canTrace ) -> bool {
        const eastl::array<bool, 3> isAvailable{ true, true, canTrace };
        return DrawExplainedChoice( "##renderer_indirect_method", method, kIndirectMethodKeys, kIndirectMethodHelpKeys, isAvailable );
    }

    static auto DrawIndirectQuality( const char *id, renderer::IndirectLightingQuality &quality ) -> bool {
        static constexpr eastl::array<bool, 3> kIsAvailable{ true, true, true };
        return DrawExplainedChoice( id, quality, kIndirectQualityKeys, kIndirectQualityHelpKeys, kIsAvailable );
    }

    static auto DrawStatisticsRows( const eastl::vector<renderer::InfoOverlayRow> &rows ) -> void {
        using Style = renderer::InfoOverlayRowStyle;
        bool tableOpen{};
        core::u32 section{};

        const auto closeTable{ [&tableOpen] {
            if ( tableOpen ) {
                ImGui::EndTable();
                tableOpen = false;
            }
        } };

        for ( const auto &row: rows ) {
            switch ( row.mStyle ) {
                case Style::eTitle:
                case Style::eHeading:
                    closeTable();
                    ImGui::SeparatorText( row.mLabel.c_str() );
                    break;
                case Style::eSubtitle:
                case Style::eNote:
                    closeTable();
                    ImGui::TextDisabled( "%s", row.mLabel.c_str() );
                    break;
                case Style::eRule:
                    closeTable();
                    break;
                case Style::eRow: {
                    if ( !tableOpen ) {
                        tableOpen = BeginRendererRows( string::Format( "##Statistics{}", section++ ).c_str(), ImGuiTableFlags_RowBg );
                    }

                    if ( !tableOpen ) {
                        break;
                    }

                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( row.mLabel.c_str() );
                    ImGui::TableNextColumn();

                    const bool accented{ row.mAccent != renderer::InfoOverlayAccent::eNone };
                    if ( accented ) {
                        const auto &color{ row.mAccent == renderer::InfoOverlayAccent::eCpuBound ? renderer::kInfoCpuBoundColor : renderer::kInfoGpuBoundColor };
                        ImGui::PushStyleColor( ImGuiCol_Text, ImVec4{ color.x, color.y, color.z, color.w } );
                    }

                    // Right-aligned when it fits, wrapped otherwise.
                    const core::f32 width{ ImGui::CalcTextSize( row.mValue.c_str() ).x };
                    const core::f32 available{ ImGui::GetContentRegionAvail().x };

                    if ( width <= available ) {
                        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + available - width );
                        ImGui::TextUnformatted( row.mValue.c_str() );
                    }
                    else {
                        ImGui::TextWrapped( "%s", row.mValue.c_str() );
                    }

                    if ( accented ) {
                        ImGui::PopStyleColor();
                    }
                    break;
                }
            }
        }

        closeTable();
    }

    static auto GetAntiAliasingHelp( const renderer::AntiAliasing method ) -> eastl::string {
        switch ( method ) {
            case renderer::AntiAliasing::eMsaa:
                return MKT_LOC( "renderer_msaa_covers_opaque_and_transparent_meshes_post_effects_text_particles" );
            case renderer::AntiAliasing::eTemporal:
                return MKT_LOC( "renderer_temporal_help" );
            case renderer::AntiAliasing::eDlaa:
                return MKT_LOC( "renderer_dlaa_help" );
            case renderer::AntiAliasing::eSmaa:
                return MKT_LOC( "renderer_smaa_help" );
            default:
                return MKT_LOC( "renderer_no_anti_aliasing_help" );
        }
    }

    // How meshes are lit. MSAA draws forward whatever is chosen, so there is nothing to choose then.
    static auto DrawShadingPath( renderer::SceneRenderSettings &settings ) -> bool {
        const bool isMultisampled{ renderer::GetSceneMultisampling( settings ) != renderer::rhi::Multisampling::eMsaaX1 };
        const auto *device{ renderer::RenderSystem::Get()->GetGpuDevice() };
        const bool isSupported{ device->IsGraphicsApi( renderer::rhi::GraphicsAPI::eVulkan ) || device->IsGraphicsApi( renderer::rhi::GraphicsAPI::eD3D12 ) };
        int path{ core::as<int>( isSupported ? renderer::GetShadingPath( settings ) : renderer::ShadingPath::eForward ) };

        RendererControlRow( MKT_LOC( "renderer_shading_path" ).c_str() );
        ImGui::BeginDisabled( isMultisampled || !isSupported || settings.mRayTracing.mPathTracingEnabled );
        const bool changed{ ImGui::Combo( "##renderer_shading_path", &path, MKT_LOC( "renderer_shading_paths" ).c_str() ) };
        ImGui::EndDisabled();

        if ( changed ) {
            settings.mShadingPath = core::as<renderer::ShadingPath>( path );
        }

        if ( ImGui::IsItemHovered( ImGuiHoveredFlags_AllowWhenDisabled ) ) {
            ImGui::SetTooltip( "%s", MKT_LOC( isMultisampled ? "renderer_shading_path_msaa" : "renderer_shading_path_help" ).c_str() );
        }

        const bool isDeferred{ isSupported && !settings.mRayTracing.mPathTracingEnabled && renderer::GetShadingPath( settings ) == renderer::ShadingPath::eDeferred };
        ImGui::BeginDisabled( !isDeferred );
        RendererControlRow( MKT_LOC( "renderer_shared_light" ).c_str() );
        const bool shared{ imgui::widget::ToggleSwitch( "##renderer_shared_light", settings.mSharedLightEnabled ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_shared_light_help" ).c_str() );
        ImGui::EndDisabled();

        return changed || shared;
    }

    // Meshes drawn from clusters: whether, and how much memory their clusters may take.
    static auto DrawVirtualGeometry( renderer::SceneRenderSettings &settings ) -> bool {
        static constexpr f32 kPercent{ 100.0f };
        const auto *device{ renderer::RenderSystem::Get()->GetGpuDevice() };
        const bool isSupported{ device->IsFeatureRequested( renderer::rhi::GpuFeatureSupportFlagsBits::MeshShaders ) &&
                                device->IsFeatureSupported( renderer::rhi::GpuFeatureSupportFlagsBits::MeshShaders ) };
        const bool isDeferred{ renderer::GetShadingPath( settings ) == renderer::ShadingPath::eDeferred && !settings.mRayTracing.mPathTracingEnabled };
        bool isEnabled{ settings.mVirtualGeometryEnabled && isSupported && isDeferred };

        RendererControlRow( MKT_LOC( "renderer_virtual_geometry" ).c_str() );
        ImGui::BeginDisabled( !isSupported || !isDeferred );
        bool changed{ imgui::widget::ToggleSwitch( "##renderer_virtual_geometry", isEnabled ) };
        ImGui::EndDisabled();

        if ( changed ) {
            settings.mVirtualGeometryEnabled = isEnabled;
        }

        ImGui::SameLine();
        imgui::widget::MakeHelpPopUp( MKT_LOC( !isSupported ? "renderer_virtual_geometry_unsupported" : !isDeferred ? "renderer_virtual_geometry_deferred" : "renderer_virtual_geometry_help" ).c_str() );

        bool withPlants{ settings.mPlantClustersEnabled && isEnabled };
        RendererControlRow( MKT_LOC( "renderer_plant_clusters" ).c_str() );
        ImGui::BeginDisabled( !isEnabled );

        if ( imgui::widget::ToggleSwitch( "##renderer_plant_clusters", withPlants ) ) {
            settings.mPlantClustersEnabled = withPlants;
            changed = true;
        }

        ImGui::EndDisabled();
        ImGui::SameLine();
        imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_plant_clusters_help" ).c_str() );

        // Another way to draw the same picture, to compare how long both take.
        const bool canCompute{ isSupported && device->IsFeatureSupported( renderer::rhi::GpuFeatureSupportFlagsBits::BufferInt64Atomics ) };
        bool isComputing{ settings.mComputeClustersEnabled && isEnabled && canCompute };
        RendererControlRow( MKT_LOC( "renderer_compute_clusters" ).c_str() );
        ImGui::BeginDisabled( !isEnabled || !canCompute );

        if ( imgui::widget::ToggleSwitch( "##renderer_compute_clusters", isComputing ) ) {
            settings.mComputeClustersEnabled = isComputing;
            changed = true;
        }

        ImGui::EndDisabled();
        ImGui::SameLine();
        imgui::widget::MakeHelpPopUp( MKT_LOC( canCompute ? "renderer_compute_clusters_help" : "renderer_compute_clusters_unsupported" ).c_str() );

        RendererControlRow( MKT_LOC( "renderer_cluster_memory" ).c_str() );
        ImGui::BeginDisabled( !isEnabled );
        auto percent{ settings.mClusterMemoryShare * kPercent };

        if ( imgui::widget::Slider( "##renderer_cluster_memory", percent,
                 core::float2{ renderer::kSmallestClusterMemoryShare, renderer::kLargestClusterMemoryShare } * kPercent, "%.0f %%" ) ) {
            settings.mClusterMemoryShare = percent / kPercent;
            changed = true;
        }

        ImGui::EndDisabled();
        ImGui::SameLine();
        imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_cluster_memory_help" ).c_str() );
        return changed;
    }

    // How the scene for rays is built, where the graphics card has a faster way: off and grayed out with the reason elsewhere.
    static auto DrawRaySceneSwitch( const eastl::string_view key, const eastl::string_view reason, const bool isSupported, bool &isWanted ) -> bool {
        const eastl::string name{ key.data(), key.size() };
        bool isEnabled{ isWanted && isSupported };
        RendererControlRow( MKT_LOC( name ).c_str() );
        ImGui::BeginDisabled( !isSupported );
        const bool isChanged{ imgui::widget::ToggleSwitch( string::Format( "##{}", name ).c_str(), isEnabled ) };
        ImGui::EndDisabled();
        ImGui::SameLine();
        const eastl::string help{ isSupported ? name + "_help" : eastl::string{ reason.data(), reason.size() } };
        imgui::widget::MakeHelpPopUp( MKT_LOC( help ).c_str() );

        if ( isChanged ) {
            isWanted = isEnabled;
        }

        return isChanged;
    }

    // Count settings use the same round slider + exact input as float
    // properties, quantized back to whole samples at this UI boundary.
    /**
     * Settings in RenderGraphKey rebuild the view's graph when they change. Their widget edits a
     * copy kept in ImGui's state storage while it is held, and the value is applied once it is
     * released, so one drag rebuilds once instead of once per value passed. @p draw draws the
     * widget for an int and returns whether it changed it.
     */
    template<typename Draw>
    static auto ApplyOnRelease( const char *id, core::u32 &value, Draw &&draw ) -> bool {
        ImGui::PushID( id );
        auto *storage{ ImGui::GetStateStorage() };
        const ImGuiID editingKey{ ImGui::GetID( "editing" ) };
        const ImGuiID pendingKey{ ImGui::GetID( "pending" ) };
        const bool pending{ storage->GetBool( pendingKey, false ) };
        int editing{ pending ? storage->GetInt( editingKey ) : core::as<int>( value ) };

        // A group, so a widget made of several items counts as one.
        ImGui::BeginGroup();
        const bool edited{ draw( editing ) };
        ImGui::EndGroup();

        bool applied{};

        if ( edited || pending ) {
            if ( ImGui::IsItemActive() ) {
                storage->SetInt( editingKey, editing );
                storage->SetBool( pendingKey, true );
            }
            else {
                applied = core::as<core::u32>( editing ) != value;
                value = core::as<core::u32>( editing );
                storage->SetBool( pendingKey, false );
            }
        }

        ImGui::PopID();
        return applied;
    }

    static auto DrawGtaoCountProperty( const char *id, core::u32 &value, core::u32 minimum, core::u32 maximum ) -> bool {
        core::f32 edited{ core::as<core::f32>( value ) };
        const bool changed{ DrawFloatProperty( id, &edited,
            { core::as<core::f32>( minimum ), core::as<core::f32>( maximum ) }, "%.0f", true ) };
        if ( changed ) {
            value = core::as<core::u32>( glm::round( edited ) );
        }
        return changed;
    }

    static auto DrawCortaoSettings( CortaoSettings &cortao ) -> bool {
        bool changed{};

        RendererControlRow( MKT_LOC( "renderer_cortao_screen_radius" ).c_str() );
        changed |= DrawFloatProperty( "##CortaoScreenRadius", &cortao.mMaxScreenRadius,
            { CortaoSettings::kMinScreenRadius, CortaoSettings::kMaxScreenRadius }, "%.3f", true );
        RendererControlRow( MKT_LOC( "renderer_cortao_mip_bias" ).c_str() );
        changed |= DrawFloatProperty( "##CortaoMipBias", &cortao.mMipBias,
            { CortaoSettings::kMinMipBias, CortaoSettings::kMaxMipBias }, "%.2f", true );
        RendererControlRow( MKT_LOC( "renderer_cortao_slope_compensation" ).c_str() );
        changed |= DrawFloatProperty( "##CortaoSlopeCompensation", &cortao.mMaxSlopeCompensation,
            { CortaoSettings::kMinSlopeCompensation, CortaoSettings::kMaxSlopeCompensation }, "%.2f", true );

        return changed;
    }

    static auto DrawCortaoAdvancedSettings( CortaoSettings &cortao ) -> bool {
        bool changed{};

        RendererControlRow( MKT_LOC( "renderer_cortao_backface_threshold" ).c_str() );
        changed |= DrawFloatProperty( "##CortaoBackfaceThreshold", &cortao.mBackfaceThreshold,
            { CortaoSettings::kMinBackfaceThreshold, CortaoSettings::kMaxBackfaceThreshold }, "%.2f", true );
        RendererControlRow( MKT_LOC( "renderer_cortao_backface_boost" ).c_str() );
        changed |= DrawFloatProperty( "##CortaoBackfaceBoost", &cortao.mBackfaceBoost,
            { 0.0f, CortaoSettings::kMaxBackfaceBoost }, "%.2f", true );
        RendererControlRow( MKT_LOC( "renderer_cortao_depth_sensitivity" ).c_str() );
        changed |= DrawFloatProperty( "##CortaoDepthSensitivity", &cortao.mFilterDepthSensitivity,
            { CortaoSettings::kMinFilterDepthSensitivity, CortaoSettings::kMaxFilterDepthSensitivity }, "%.0f", true );
        RendererControlRow( MKT_LOC( "renderer_cortao_normal_sensitivity" ).c_str() );
        changed |= DrawFloatProperty( "##CortaoNormalSensitivity", &cortao.mFilterNormalSensitivity,
            { CortaoSettings::kMinFilterNormalSensitivity, CortaoSettings::kMaxFilterNormalSensitivity }, "%.1f", true );

        return changed;
    }

    static auto DrawGtaoSettings( GtaoSettings &gtao ) -> bool {
        bool changed{};

        RendererControlRow( MKT_LOC( "renderer_gtao_radius" ).c_str() );
        changed |= DrawFloatProperty( "##GtaomRadius", &gtao.mRadius, { 0.01f, 20.00f }, "%.3f", true );
        RendererControlRow( MKT_LOC( "renderer_gtao_falloff" ).c_str() );
        changed |= DrawFloatProperty( "##GtaomFalloffRange", &gtao.mFalloffRange, { 0.05f, 1.00f }, "%.3f", true );
        RendererControlRow( MKT_LOC( "renderer_gtao_power" ).c_str() );
        changed |= DrawFloatProperty( "##GtaomFinalValuePower", &gtao.mFinalValuePower, { 0.50f, 4.00f }, "%.2f", true );
        RendererControlRow( MKT_LOC( "renderer_gtao_slices" ).c_str() );
        changed |= DrawGtaoCountProperty( "##GtaomSlices", gtao.mSlices, 1u, GtaoSettings::kMaxSlices );
        RendererControlRow( MKT_LOC( "renderer_gtao_steps" ).c_str() );
        changed |= DrawGtaoCountProperty( "##GtaomStepsPerSlice", gtao.mStepsPerSlice, 1u, GtaoSettings::kMaxStepsPerSlice );
        RendererControlRow( MKT_LOC( "renderer_gtao_denoise_passes" ).c_str() );
        // Denoise passes change the graph.
        changed |= ApplyOnRelease( "GtaoDenoisePasses", gtao.mDenoisePasses, []( int &passes ) {
            core::u32 count{ core::as<core::u32>( passes ) };
            const bool edited{ DrawGtaoCountProperty( "##GtaomDenoisePasses", count, 0u, GtaoSettings::kMaxDenoisePasses ) };
            passes = core::as<int>( count );
            return edited;
        } );
        RendererControlRow( MKT_LOC( "renderer_gtao_denoise_strength" ).c_str() );
        changed |= DrawFloatProperty( "##GtaoDenoiseStrength", &gtao.mDenoiseStrength, { 0.0f, 1.0f }, "%.2f", true );

        return changed;
    }

    static auto DrawGtaoAdvancedSettings( GtaoSettings &gtao ) -> bool {
        bool changed{};

        RendererControlRow( MKT_LOC( "renderer_gtao_radius_multiplier" ).c_str() );
        changed |= DrawFloatProperty( "##GtaomRadiusMultiplier", &gtao.mRadiusMultiplier, { 0.50f, 3.00f }, "%.3f", true );
        RendererControlRow( MKT_LOC( "renderer_gtao_distribution" ).c_str() );
        changed |= DrawFloatProperty( "##GtaomSampleDistributionPower", &gtao.mSampleDistributionPower, { 1.00f, 3.00f }, "%.3f", true );
        RendererControlRow( MKT_LOC( "renderer_gtao_thin_occluders" ).c_str() );
        changed |= DrawFloatProperty( "##GtaomThinOccluderCompensation", &gtao.mThinOccluderCompensation, { 0.00f, 1.00f }, "%.3f", true );
        RendererControlRow( MKT_LOC( "renderer_gtao_mip_offset" ).c_str() );
        changed |= DrawFloatProperty( "##GtaomDepthMipOffset", &gtao.mDepthMipOffset, { 0.00f, 6.00f }, "%.3f", true );

        return changed;
    }

    static auto DrawSsaoSettings( SsaoSettings &ssao ) -> bool {
        bool changed{};

        RendererControlRow( MKT_LOC( "renderer_ssao_radius" ).c_str() );
        changed |= DrawFloatProperty( "##SsaoRadius", &ssao.mRadius, { SsaoSettings::kMinRadius, SsaoSettings::kMaxRadius }, "%.3f", true );
        RendererControlRow( MKT_LOC( "renderer_ssao_bias" ).c_str() );
        changed |= DrawFloatProperty( "##SsaoBias", &ssao.mBias, { 0.0f, SsaoSettings::kMaxBias }, "%.3f", true );
        RendererControlRow( MKT_LOC( "renderer_ssao_samples" ).c_str() );
        changed |= DrawGtaoCountProperty( "##SsaoSamples", ssao.mSamples, SsaoSettings::kMinSamples, SsaoSettings::kMaxSamples );
        RendererControlRow( MKT_LOC( "renderer_ssao_blur_radius" ).c_str() );
        changed |= DrawGtaoCountProperty( "##SsaoBlurRadius", ssao.mBlurRadius, 0u, SsaoSettings::kMaxBlurRadius );
        RendererControlRow( MKT_LOC( "renderer_ssao_blur_depth" ).c_str() );
        changed |= DrawFloatProperty( "##SsaoBlurDepth", &ssao.mBlurDepthSigma,
            { SsaoSettings::kMinBlurDepthSigma, SsaoSettings::kMaxBlurDepthSigma }, "%.3f", true );

        return changed;
    }

    // One collapsing header per method. Their Enabled boxes share one method field, so
    // checking one clears the others; unchecking the active one turns AO off.
    template<typename DrawRows, typename DrawAdvanced>
    static auto DrawAmbientOcclusionMethod( AmbientOcclusionSettings &occlusion, AmbientOcclusionMethod method, core::cstr label,
        core::f32 &intensity, DrawRows &&drawRows, DrawAdvanced &&drawAdvanced ) -> bool {
        bool changed{};

        ImGui::PushID( static_cast<core::i32>( method ) );
        imgui::widget::DrawNode( label, [&]() -> void {
            bool enabled{ occlusion.mMethod == method };

            if ( BeginRendererRows( "AmbientOcclusionRows" ) ) {
                RendererControlRow( MKT_LOC( "renderer_enabled" ).c_str() );

                if ( imgui::widget::ToggleSwitch( "##Enabled", enabled ) ) {
                    occlusion.mMethod = enabled ? method : AmbientOcclusionMethod::eNone;
                    changed = true;
                }

                ImGui::BeginDisabled( !enabled );
                RendererControlRow( MKT_LOC( "renderer_intensity" ).c_str() );
                changed |= DrawFloatProperty( "##Intensity", &intensity, { 0.0f, kMaxAmbientOcclusionIntensity }, "%.2f", true );
                changed |= drawRows();
                ImGui::EndDisabled();
                ImGui::EndTable();
            }

            if ( ImGui::TreeNode( "Advanced", "%s", MKT_LOC( "renderer_ao_advanced" ).c_str() ) ) {
                ImGui::BeginDisabled( !enabled );

                if ( BeginRendererRows( "AmbientOcclusionAdvancedRows" ) ) {
                    changed |= drawAdvanced();
                    ImGui::EndTable();
                }

                ImGui::EndDisabled();
                ImGui::TreePop();
            }
        } );
        ImGui::PopID();

        return changed;
    }

    static auto DrawAmbientOcclusionSettings( SceneRenderSettings &settings ) -> bool {
        auto &occlusion{ settings.mAmbientOcclusion };
        const auto none{ [] { return false; } };
        bool changed{};

        changed |= DrawAmbientOcclusionMethod( occlusion, AmbientOcclusionMethod::eSsao, MKT_LOC( "renderer_ssao" ).c_str(),
            occlusion.mSsao.mIntensity, [&] { return DrawSsaoSettings( occlusion.mSsao ); }, none );
        changed |= DrawAmbientOcclusionMethod( occlusion, AmbientOcclusionMethod::eCortao, MKT_LOC( "renderer_cortao" ).c_str(),
            occlusion.mCortao.mIntensity, [&] { return DrawCortaoSettings( occlusion.mCortao ); },
            [&] { return DrawCortaoAdvancedSettings( occlusion.mCortao ); } );
        changed |= DrawAmbientOcclusionMethod( occlusion, AmbientOcclusionMethod::eGtao, MKT_LOC( "renderer_gtao" ).c_str(),
            occlusion.mGtao.mIntensity, [&] { return DrawGtaoSettings( occlusion.mGtao ); },
            [&] { return DrawGtaoAdvancedSettings( occlusion.mGtao ); } );

        if ( occlusion.mMethod != AmbientOcclusionMethod::eNone && settings.mRayTracing.mAmbientOcclusionEnabled ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "renderer_ao_rt_override" ).c_str() );
        }

        return changed;
    }

    static auto GetPathShaderStateText( renderer::PathShaderState state ) -> const char * {
        switch ( state ) {
            case renderer::PathShaderState::eBuilding:
                return "Being built, drawn without rays meanwhile";
            case renderer::PathShaderState::eSpecialized:
                return "Built for this scene";
            case renderer::PathShaderState::eFailed:
                return "Could not be built ( see log ), drawn without rays";
            default:
                return "With every feature";
        }
    }

    static auto DrawShadowDiagnostics( const renderer::ShadowDiagnostics &shadows ) -> void {
        ImGui::SeparatorText( MKT_LOC( "renderer_shadow_coverage" ).c_str() );
        if ( ImGui::BeginTable( "ShadowCoverage", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings ) ) {
            ImGui::TableSetupColumn( MKT_LOC( "lighting_lights" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 2.0f );
            ImGui::TableSetupColumn( MKT_LOC( "renderer_active_lights" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( MKT_LOC( "renderer_mapped_lights" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableHeadersRow();

            const eastl::array types{
                MKT_LOC( "renderer_directional" ).c_str(),
                MKT_LOC( "renderer_point" ).c_str(),
                MKT_LOC( "renderer_spot" ).c_str(),
                MKT_LOC( "renderer_area_light" ).c_str()
            };

            for ( core::usize type{}; type < types.size(); ++type ) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextWrapped( "%s", types[type] );

                ImGui::TableNextColumn();
                RendererMetricValue( string::Format( "{}", shadows.mActiveLights[type] ).c_str() );
                ImGui::TableNextColumn();
                RendererMetricValue( string::Format( "{}", shadows.mMappedLights[type] ).c_str() );
            }

            ImGui::EndTable();
        }

        ImGui::SeparatorText( MKT_LOC( "renderer_shadow_submissions" ).c_str() );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_shadow_maps_require_cast_shadows_on_the_light_up_to" ).c_str() );

        if ( BeginRendererRows( "ShadowSubmissions", ImGuiTableFlags_RowBg ) ) {
            RendererMetricRow( MKT_LOC( "renderer_shadow_depth_maps_label" ).c_str(),
                string::Format( "{}", shadows.mSubmittedMaps ).c_str() );
            RendererMetricRow( MKT_LOC( "renderer_shadow_batches_per_map_label" ).c_str(),
                string::Format( "{}", shadows.mCasterBatches ).c_str() );
            RendererMetricRow( MKT_LOC( "renderer_shadow_batches_label" ).c_str(),
                string::Format( "{}", shadows.mSubmittedBatches ).c_str() );

            RendererMetricRow( MKT_LOC( "renderer_shadow_maps_kept" ).c_str(),
                string::Format( "{}", shadows.mKeptMaps ).c_str() );

            // Texels of the sun's maps at a few distances: how fine a shadow's edge can be there.
            for ( const auto distance: { 2.0f, 10.0f, 50.0f } ) {
                const auto &ends{ shadows.mCascadeEnds };
                const auto cascade{ eastl::find_if( ends.begin(), ends.end(), [&]( const core::f32 end ) { return end >= distance; } ) };

                if ( cascade != ends.end() ) {
                    const auto centimeters{ shadows.mCascadeTexels[static_cast<core::usize>( cascade - ends.begin() )] * 100.0f };
                    RendererMetricRow( string::Format( fmt::runtime( MKT_LOC( "renderer_shadow_texel_at" ).c_str() ), static_cast<int>( distance ) ).c_str(),
                        string::Format( "{:.1f} cm", centimeters ).c_str() );
                }
            }

            if ( shadows.mPages.mCapacity > 0 ) {
                RendererMetricRow( MKT_LOC( "renderer_shadow_pages_wanted" ).c_str(),
                    string::Format( "{} / {}", shadows.mPages.mWanted, shadows.mPages.mCapacity ).c_str() );
                RendererMetricRow( MKT_LOC( "renderer_shadow_pages_drawn" ).c_str(),
                    string::Format( "{}", shadows.mPages.mDrawn ).c_str() );
            }

            // Casters are culled per map on the GPU, so no CPU culling counts exist.

            ImGui::EndTable();
        }
    }

    RendererPanel::RendererPanel( const RendererPanelCreateInfo &createInfo )
        : Panel{ "Renderer", "Panel", createInfo.mGroup, createInfo.mIsToggleable },
          mEditorState{ createInfo.mState } {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_POWER_SETTINGS_NEW, mPanelName );

        if ( !mEditorState->mEditorRenderer || !mEditorState->mEditorRenderer->IsRenderAvailable() ) {
            return;
        }

        // Construct the node graph for pass dependencies
        imgui::GraphEditorBuilder builder{};
        auto &nodeControl{ GetGraphInspection( *mEditorState->mEditorRenderer ).GetNodeControl() };

        for ( const auto &entry: nodeControl.mNodes ) {
            const auto &passName{ entry.first };
            const auto &pass{ entry.second };

            builder.PushNode( passName );
        }

        mGraphEditor.Build( builder );
    }

    // Shown, not editable: the renderer supports no other system yet.
    static auto DrawCoordinateSystem( const SceneRenderSettings &settings ) -> void {
        if ( !ImGui::CollapsingHeader( MKT_LOC( "coordinate_system" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        if ( BeginRendererRows( "CoordinateSystem" ) ) {
            // Combo items follow CoordinateSystem.
            int system{ core::as<int>( settings.mCoordinateSystem ) };
            RendererControlRow( MKT_LOC( "coordinate_system" ).c_str() );
            ImGui::BeginDisabled();
            ( void )ImGui::Combo( "##CoordinateSystem", &system, MKT_LOC( "coordinate_system_options" ).c_str() );
            ImGui::EndDisabled();

            ImGui::EndTable();
        }

        ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eWarning ) );
        ImGui::TextWrapped( "%s", MKT_LOC( "renderer_coordinate_system_fixed" ).c_str() );
        ImGui::PopStyleColor();
    }

    auto RendererPanel::OnRender( float timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( ImVec2{ 420.0f, 640.0f }, ImGuiCond_FirstUseEver );
        if ( !imgui::BeginWindow( GetHeaderName().data(), MKT_ADDRESSOF( mPanelIsVisible ), ImGuiWindowFlags_NoCollapse ) ) {
            ImGui::End();
            return;
        }

        if ( !mEditorState->mEditorRenderer || !mEditorState->mEditorRenderer->IsRenderAvailable() ) {
            ImGui::TextWrapped( MKT_LOC( "renderer_scene_rendering_is_unavailable_with_the_selected_graphics_backend_you" ).c_str() );
            ImGui::End();
            return;
        }

        // The editor renderer's settings are saved with the project. Tone mapping
        // belongs to the scene and records its own step, which ends this gesture unrecorded.
        const auto capture = [this]() -> eastl::optional<eastl::string> { return CaptureProjectSettings( *mEditorState ); };
        mUndoGesture.Begin( mEditorState->mUndo, capture );

        auto &sceneRenderer{ *mEditorState->mEditorRenderer };

        const auto *gpuDevice{ renderer::RenderSystem::Get()->GetGpuDevice() };
        const bool rayTracingPipelines{
            gpuDevice->IsFeatureSupported( renderer::rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
            gpuDevice->IsFeatureRequested( renderer::rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines )
        };

        if ( sceneRenderer.IsPreparing() ) {
            ImGui::TextWrapped( "Preparing renderer pipelines..." );
        }

        // A failed rebuild keeps the previous graph running: say so, or settings look ignored.
        if ( const auto &error{ GetDiagnostics( sceneRenderer ).GetRenderStateError() }; !error.empty() ) {
            ImGui::PushStyleColor( ImGuiCol_Text, kRenderStateErrorColor );
            ImGui::TextWrapped( "%s %s", MKT_LOC( "renderer_settings_not_applied" ).c_str(), error.c_str() );
            ImGui::PopStyleColor();
        }

        // The panel's groups: the renderer itself, the path tracer, rasterization, then the features
        // both share.
        ImGui::SeparatorText( MKT_LOC( "renderer_section_renderer" ).c_str() );

        // The info overlay's numbers here too; while playing they are the Game preview's.
        if ( ImGui::CollapsingHeader( MKT_LOC( "renderer_statistics" ).c_str() ) ) {
            if ( BeginRendererRows( "RendererStatistics" ) ) {
                RendererControlRow( MKT_LOC( "renderer_statistics_overlay" ).c_str() );
                imgui::widget::ToggleSwitch( "##renderer_statistics_overlay", mEditorState->mShowRendererInfo );

                // Combo items follow OverlayCorner.
                RendererControlRow( MKT_LOC( "renderer_statistics_corner" ).c_str() );
                auto corner{ core::as<int>( mEditorState->mRendererInfoCorner ) };
                if ( ImGui::Combo( "##renderer_statistics_corner", &corner, MKT_LOC( "renderer_statistics_corners" ).c_str() ) ) {
                    mEditorState->mRendererInfoCorner = core::as<renderer::OverlayCorner>( corner );
                }

                // And these GpuOverlayDetail.
                RendererControlRow( MKT_LOC( "viewport_gpu_overlay" ).c_str() );
                auto gpuOverlay{ core::as<int>( mEditorState->mGpuOverlay ) };
                if ( ImGui::Combo( "##gpu_overlay", &gpuOverlay, MKT_LOC( "viewport_gpu_overlay_options" ).c_str() ) ) {
                    mEditorState->mGpuOverlay = core::as<renderer::GpuOverlayDetail>( gpuOverlay );
                }

                imgui::widget::ItemTooltip( "%s", MKT_LOC( "viewport_gpu_overlay_help" ).c_str() );

                RendererControlRow( MKT_LOC( "renderer_gpu_overlay_corner" ).c_str() );
                auto gpuCorner{ core::as<int>( mEditorState->mGpuOverlayCorner ) };
                if ( ImGui::Combo( "##gpu_overlay_corner", &gpuCorner, MKT_LOC( "renderer_statistics_corners" ).c_str() ) ) {
                    mEditorState->mGpuOverlayCorner = core::as<renderer::OverlayCorner>( gpuCorner );
                }

                ImGui::EndTable();
            }

            const auto *measured{ mEditorState->mRuntimeActive && mEditorState->mGameRenderer ? mEditorState->mGameRenderer : &sceneRenderer };

            DrawStatisticsRows( GetDiagnostics( *measured ).GetStatisticsRows() );
        }

        DrawCoordinateSystem( sceneRenderer.GetSettings() );

        if ( sceneRenderer.GetType() == renderer::SceneRendererType::eCompatibility ) {
            auto changed{ false };
            auto settings{ sceneRenderer.GetSettings() };

            ImGui::SeparatorText( MKT_LOC( "renderer_section_rasterization" ).c_str() );
            if ( ImGui::CollapsingHeader( MKT_LOC( "renderer_shadows" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                if ( BeginRendererRows( "CompatibilityShadows" ) ) {
                    int quality{ core::as<int>( settings.mShadowQuality ) };
                    RendererControlRow( MKT_LOC( "renderer_quality" ).c_str() );
                    if ( ImGui::Combo( "##ShadowQuality", &quality, MKT_LOC( "renderer_shadow_qualities" ).c_str() ) ) {
                        settings.mShadowQuality = static_cast<renderer::ShadowMapQuality>( quality );
                        changed = true;
                    }

                    RendererControlRow( MKT_LOC( "renderer_shadow_distance" ).c_str() );
                    changed |= imgui::widget::Slider( "##ShadowDistance", settings.mShadowDistance, core::float2{ renderer::kMinimumShadowDistance, 700.0f } );

                    ImGui::EndTable();
                }

                DrawShadowDiagnostics( GetDiagnostics( sceneRenderer ).GetShadowDiagnostics() );
            }

            ImGui::SeparatorText( MKT_LOC( "renderer_section_features" ).c_str() );
            if ( ImGui::CollapsingHeader( MKT_LOC( "renderer_entity_selection_outline" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) &&
                 BeginRendererRows( "CompatibilityOutline" ) ) {
                RendererControlRow( MKT_LOC( "renderer_width" ).c_str() );
                changed |= imgui::widget::Slider( "##OutlineWidth", settings.mSelectionOutlineWidth,
                    core::float2{ renderer::kMinOutlineWidth, renderer::kMaxOutlineWidth }, "%.1f px" );

                RendererControlRow( MKT_LOC( "outline_fade" ).c_str() );
                changed |= imgui::widget::Slider( "##OutlineFade", settings.mSelectionOutlineFade, core::float2{ 0.0f, 1.0f }, "%.2f" );
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "outline_fade_help" ).c_str() );

                RendererControlRow( MKT_LOC( "renderer_color" ).c_str() );
                changed |= ImGui::ColorEdit4( "##OutlineColor", &settings.mSelectionOutlineColor.x,
                    ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_DisplayRGB );

                ImGui::EndTable();
            }

            if ( changed ) {
                sceneRenderer.ApplySettings( settings );
            }

            ImGui::End();
            return;
        }

        {
            auto &renderer{ sceneRenderer };
            auto settings{ renderer.GetSettings() };
            bool changed{};

            if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "renderer_render_targets", "Render targets" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                if ( BeginRendererRows( "RenderTargetSettings" ) ) {
                    int resolution{ static_cast<int>( settings.mResolution ) };

                    RendererControlRow( MKT_LOC( "renderer_resolution" ).c_str() );
                    if ( ImGui::Combo( "##renderer_resolution", &resolution,
                             "1280 x 720\0"
                             "1920 x 1080\0"
                             "2560 x 1440\0"
                             "3840 x 2160\0" ) ) {
                        settings.mResolution = static_cast<renderer::rhi::RenderResolution>( resolution );
                        changed = true;
                    }

                    changed |= DrawShadingPath( settings );

                    RendererControlRow( MKT_LOC( "renderer_anti_aliasing" ).c_str() );
                    changed |= DrawAntiAliasingCombo( "##renderer_anti_aliasing", renderer::RenderSystem::Get()->GetGpuDevice(), settings );

                    if ( settings.mAntiAliasing == renderer::AntiAliasing::eTemporal ) {
                        auto &temporal{ settings.mTemporalAntiAliasing };
                        int quality{ core::as<int>( temporal.mQuality ) };

                        RendererControlRow( MKT_LOC( "renderer_temporal_quality" ).c_str() );

                        if ( ImGui::Combo( "##renderer_temporal_quality", &quality, MKT_LOC( "renderer_temporal_qualities" ).c_str() ) ) {
                            temporal.mQuality = core::as<renderer::TemporalQuality>( quality );
                            changed = true;
                        }

                        imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_temporal_quality_help" ).c_str() );

                        if ( temporal.mQuality != renderer::TemporalQuality::eMedium ) {
                            RendererControlRow( MKT_LOC( "renderer_temporal_sharpness" ).c_str() );
                            changed |= DrawFloatProperty( "##renderer_temporal_sharpness", &temporal.mSharpness, { 0.0f, 1.0f }, "%.2f", true );
                        }
                    }

                    RendererControlRow( MKT_LOC( "renderer_motion_blur" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##renderer_motion_blur", settings.mMotionBlur.mEnabled );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_motion_blur_help" ).c_str() );

                    if ( settings.mMotionBlur.mEnabled ) {
                        RendererControlRow( MKT_LOC( "renderer_motion_blur_shutter" ).c_str() );
                        changed |= DrawFloatProperty( "##renderer_motion_blur_shutter", &settings.mMotionBlur.mShutterAngle, { 0.0f, renderer::kFullShutterAngle }, "%.0f\u00b0", true );
                        imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_motion_blur_shutter_help" ).c_str() );
                    }

                    RendererControlRow( MKT_LOC( "renderer_soft_glints" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##renderer_soft_glints", settings.mGlintsSoftened );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_soft_glints_help" ).c_str() );

                    RendererControlRow( MKT_LOC( "renderer_output_view" ).c_str() );
                    ImGui::BeginDisabled( !renderer.IsRenderAvailable() );
                    if ( ImGui::BeginCombo( "##renderer_output_view", GetRenderOutputLabel( renderer ).c_str(), ImGuiComboFlags_HeightLargest ) ) {
                        DrawRenderOutputChoices( renderer, mEditorState->mFinalComposition );
                        ImGui::EndCombo();
                    }
                    ImGui::EndDisabled();

                    ImGui::EndTable();
                }

                ImGui::TextWrapped( "%s", GetAntiAliasingHelp( settings.mAntiAliasing ).c_str() );

                // Kept on screen while the view is active, unlike the menu entry's tooltip.
            }

            ImGui::SeparatorText( MKT_LOC( "renderer_section_path_tracing" ).c_str() );
            if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "renderer_hardware_ray_tracing", "Hardware ray tracing" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                const auto *device{ renderer::RenderSystem::Get()->GetGpuDevice() };
                const bool supported{ rayTracingPipelines };
                const bool hybridSupported{ device->IsGraphicsApi( renderer::rhi::GraphicsAPI::eVulkan ) || device->IsGraphicsApi( renderer::rhi::GraphicsAPI::eD3D12 ) };
                auto &tracing{ settings.mRayTracing };
                ImGui::BeginDisabled( !supported );

                ImGui::SeparatorText( MKT_LOC( "renderer_ray_scene" ).c_str() );
                if ( BeginRendererRows( "RaySceneSettings" ) ) {
                    changed |= DrawRaySceneSwitch( "renderer_ray_clusters", "renderer_ray_scene_unsupported", renderer::VirtualRayGeometry::IsSupported(), tracing.mClustersEnabled );
                    changed |= DrawRaySceneSwitch( "renderer_ray_partitions", "renderer_ray_scene_unsupported", renderer::RayScenePartitions::IsSupported( *device ), tracing.mPartitionsEnabled );
                    changed |= DrawRaySceneSwitch( "renderer_ray_tubes", "renderer_ray_tubes_unsupported", renderer::RayTracingModule::CanTraceTubes(), tracing.mHairTubesEnabled );
                    ImGui::EndTable();
                }

                ImGui::SeparatorText( MKT_LOC( "renderer_path_tracing" ).c_str() );
                if ( BeginRendererRows( "PathTracingSettings" ) ) {
                    RendererControlRow( MKT_LOC( "renderer_enabled" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##renderer_path_tracing", tracing.mPathTracingEnabled );

                    if ( settings.mRayTracing.mPathTracingEnabled ) {
                        int samples{ static_cast<int>( settings.mRayTracing.mPathSamplesPerFrame ) };
                        int bounces{ static_cast<int>( settings.mRayTracing.mPathMaxBounces ) };
                        int limit{ static_cast<int>( settings.mRayTracing.mPathMaxSamples ) };
                        int budget{ static_cast<int>( tracing.mPathSampleBudget ) };
                        RendererControlRow( MKT_LOC( "renderer_sample_budget" ).c_str() );
                        if ( ImGui::Combo( "##renderer_sample_budget", &budget, MKT_LOC( "renderer_sample_budgets" ).c_str() ) ) {
                            tracing.mPathSampleBudget = static_cast<renderer::PathSampleBudget>( budget );
                            changed = true;
                        }
                        imgui::widget::TooltipText( MKT_LOC( "renderer_sample_budget_tooltip" ) );

                        ImGui::BeginDisabled( tracing.mPathSampleBudget != renderer::PathSampleBudget::eFixed );
                        RendererControlRow( MKT_LOC( "renderer_samples_per_pixel" ).c_str() );
                        changed |= ImGui::SliderInt( "##renderer_samples_per_pixel",
                            &samples, 1, static_cast<int>( renderer::RayTracingConfiguration::kMaxPathSamplesPerFrame ) );
                        ImGui::EndDisabled();

                        // Combo items follow renderer::PathDensity.
                        int density{ static_cast<int>( tracing.mPathDensity ) };
                        ImGui::BeginDisabled( !settings.mDenoiser.HasMemory() );
                        RendererControlRow( MKT_LOC( "renderer_path_density" ).c_str() );
                        if ( ImGui::Combo( "##renderer_path_density", &density, MKT_LOC( "renderer_path_densities" ).c_str() ) ) {
                            tracing.mPathDensity = static_cast<renderer::PathDensity>( density );
                            changed = true;
                        }
                        imgui::widget::TooltipText( MKT_LOC( "renderer_path_density_tooltip" ) );
                        ImGui::EndDisabled();

                        RendererControlRow( MKT_LOC( "renderer_maximum_bounces" ).c_str() );
                        changed |= ImGui::SliderInt( "##renderer_maximum_bounces", &bounces, 1, 32 );
                        RendererControlRow( MKT_LOC( "renderer_spectral_rendering" ).c_str() );
                        changed |= imgui::widget::ToggleSwitch( "##renderer_spectral_rendering", tracing.mSpectralRenderingEnabled );
                        RendererControlRow( MKT_LOC( "renderer_optimize_shader" ).c_str() );
                        changed |= imgui::widget::ToggleSwitch( "##renderer_optimize_shader", tracing.mShaderSpecializationEnabled );
                        RendererControlRow( MKT_LOC( "renderer_ray_query_compute" ).c_str() );
                        changed |= imgui::widget::ToggleSwitch( "##renderer_ray_query_compute", tracing.mRayQueryComputeEnabled );
                        imgui::widget::TooltipText( MKT_LOC( "renderer_ray_query_compute_tooltip" ) );
                        core::i32 clamp{ static_cast<core::i32>( tracing.mFireflyClamp ) };
                        RendererControlRow( MKT_LOC( "renderer_firefly_clamp" ).c_str() );
                        if ( ImGui::Combo( "##renderer_firefly_clamp", &clamp, MKT_LOC( "renderer_firefly_clamps" ).c_str() ) ) {
                            tracing.mFireflyClamp = static_cast<renderer::PathFireflyClamp>( clamp );
                            changed = true;
                        }
                        imgui::widget::TooltipText( MKT_LOC( "renderer_firefly_clamp_tooltip" ) );
                        ImGui::BeginDisabled( tracing.mFireflyClamp != renderer::PathFireflyClamp::eUser );
                        RendererControlRow( MKT_LOC( "renderer_firefly_clamp_nits" ).c_str() );
                        changed |= ImGui::DragFloat( "##renderer_firefly_clamp_nits", &tracing.mFireflyClampNits, kFireflyClampDragSpeed,
                            renderer::kMinFireflyClampNits, renderer::kMaxLuminance, "%.0f nits", ImGuiSliderFlags_Logarithmic );
                        ImGui::EndDisabled();
                        RendererControlRow( MKT_LOC( "renderer_caustics" ).c_str() );
                        changed |= imgui::widget::ToggleSwitch( "##renderer_caustics", tracing.mCausticsEnabled );
                        imgui::widget::TooltipText( MKT_LOC( "renderer_caustics_tooltip" ) );
                        RendererControlRow( MKT_LOC( "renderer_adaptive_sampling" ).c_str() );
                        changed |= imgui::widget::ToggleSwitch( "##renderer_adaptive_sampling", tracing.mAdaptiveSamplingEnabled );
                        imgui::widget::TooltipText( MKT_LOC( "renderer_adaptive_sampling_tooltip" ) );
                        ImGui::BeginDisabled( !tracing.mAdaptiveSamplingEnabled );
                        RendererControlRow( MKT_LOC( "renderer_adaptive_threshold" ).c_str() );
                        changed |= ImGui::SliderFloat( "##renderer_adaptive_threshold", &tracing.mAdaptiveSamplingThreshold,
                            renderer::kMinAdaptiveSamplingThreshold, renderer::kMaxAdaptiveSamplingThreshold, "%.3f", ImGuiSliderFlags_Logarithmic );
                        ImGui::EndDisabled();
                        RendererControlRow( MKT_LOC( "renderer_shadow_catcher" ).c_str() );
                        changed |= imgui::widget::ToggleSwitch( "##renderer_shadow_catcher", tracing.mShadowCatcherEnabled );
                        imgui::widget::TooltipText( MKT_LOC( "renderer_shadow_catcher_tooltip" ) );
                        ImGui::BeginDisabled( !tracing.mShadowCatcherEnabled );
                        RendererControlRow( MKT_LOC( "renderer_shadow_catcher_height" ).c_str() );
                        changed |= ImGui::DragFloat( "##renderer_shadow_catcher_height", &tracing.mShadowCatcherHeight, kShadowCatcherDragSpeed, 0.0f, 0.0f, "%.3f m" );
                        ImGui::EndDisabled();
                        RendererControlRow( MKT_LOC( "renderer_restir" ).c_str() );
                        changed |= imgui::widget::ToggleSwitch( "##renderer_restir", tracing.mRestirDirectEnabled );
                        imgui::widget::TooltipText( MKT_LOC( "renderer_restir_tooltip" ) );
                        // Combo items follow renderer::RestirIndirectMode.
                        int restirIndirect{ static_cast<int>( tracing.mRestirIndirectMode ) };
                        RendererControlRow( MKT_LOC( "renderer_restir_indirect" ).c_str() );
                        if ( ImGui::Combo( "##renderer_restir_indirect", &restirIndirect, MKT_LOC( "renderer_restir_indirect_modes" ).c_str() ) ) {
                            tracing.mRestirIndirectMode = static_cast<renderer::RestirIndirectMode>( restirIndirect );
                            changed = true;
                        }
                        imgui::widget::TooltipText( MKT_LOC( "renderer_restir_indirect_tooltip" ) );
                        RendererControlRow( MKT_LOC( "renderer_radiance_cache" ).c_str() );
                        changed |= imgui::widget::ToggleSwitch( "##renderer_radiance_cache", tracing.mRadianceCacheEnabled );
                        imgui::widget::TooltipText( MKT_LOC( "renderer_radiance_cache_tooltip" ) );
                        RendererControlRow( MKT_LOC( "renderer_path_guiding" ).c_str() );
                        changed |= imgui::widget::ToggleSwitch( "##renderer_path_guiding", tracing.mPathGuidingEnabled );
                        imgui::widget::TooltipText( MKT_LOC( "renderer_path_guiding_tooltip" ) );
                        RendererControlRow( MKT_LOC( "renderer_openpbr_oracle" ).c_str() );
                        changed |= imgui::widget::ToggleSwitch( "##renderer_openpbr_oracle", tracing.mOpenPbrOracleEnabled );
                        imgui::widget::TooltipText( MKT_LOC( "renderer_openpbr_oracle_tooltip" ) );
                        RendererMetricRow( "Path tracer", GetPathShaderStateText( GetDiagnostics( renderer ).GetPathShaderState() ) );
                        // A denoiser with a memory never finishes.
                        ImGui::BeginDisabled( settings.mDenoiser.HasMemory() );
                        RendererControlRow( MKT_LOC( "renderer_sample_limit" ).c_str() );
                        changed |= ImGui::InputInt( "##renderer_sample_limit", &limit );
                        ImGui::EndDisabled();
                        settings.mRayTracing.mPathSamplesPerFrame = static_cast<core::u32>( glm::max( samples, 1 ) );
                        settings.mRayTracing.mPathMaxBounces = static_cast<core::u32>( glm::max( bounces, 1 ) );
                        settings.mRayTracing.mPathMaxSamples = static_cast<core::u32>( glm::max( limit, 1 ) );
                        RendererMetricRow( MKT_LOC( "renderer_accumulated_samples_label" ).c_str(),
                            string::Format( "{}", GetDiagnostics( renderer ).GetPathSampleCount() ).c_str() );

                        RendererControlRow( MKT_LOC( "renderer_accumulation" ).c_str() );
                        if ( ImGui::Button( imgui::widget::LocalizedLabel( "renderer_restart_accumulation", "Restart accumulation" ).c_str() ) ) {
                            renderer.ResetPathAccumulation();
                        }
                    }
                    ImGui::EndTable();
                }

                // Hybrid controls stay visible while the path tracer is selected.
                // Their values are retained for returning to raster rendering.
                ImGui::BeginDisabled( tracing.mPathTracingEnabled || !hybridSupported );
                ImGui::SeparatorText( MKT_LOC( "renderer_ray_traced_shadows" ).c_str() );
                if ( BeginRendererRows( "RayTracedShadowSettings" ) ) {
                    RendererControlRow( MKT_LOC( "renderer_enabled" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##renderer_ray_traced_shadows", tracing.mShadowsEnabled );
                    ImGui::BeginDisabled( !tracing.mShadowsEnabled );
                    ImGui::BeginDisabled( !renderer::RenderSystem::Get()->GetGpuDevice()->IsFeatureSupported( renderer::rhi::GpuFeatureSupportFlagsBits::RayQueries ) );
                    RendererControlRow( MKT_LOC( "renderer_sampled_lamps" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##renderer_sampled_lamps", tracing.mSampledLampsEnabled );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_sampled_lamps_help" ).c_str() );
                    ImGui::EndDisabled();
                    ImGui::BeginDisabled( tracing.mSampledLampsEnabled );
                    int samples{ core::as<int>( tracing.mShadowSamplesPerFrame ) };
                    RendererControlRow( MKT_LOC( "renderer_samples_per_pixel" ).c_str() );
                    changed |= ImGui::SliderInt( "##rt_shadow_samples", &samples, 1, 16 );
                    tracing.mShadowSamplesPerFrame = core::as<core::u32>( samples );
                    ImGui::EndDisabled();
                    ImGui::EndDisabled();
                    ImGui::EndTable();
                }
                ImGui::TextWrapped( "%s", MKT_LOC( "renderer_ray_shadow_softness_help" ).c_str() );

                ImGui::SeparatorText( MKT_LOC( "renderer_ray_traced_reflections" ).c_str() );
                if ( BeginRendererRows( "RayTracedReflectionSettings" ) ) {
                    RendererControlRow( MKT_LOC( "renderer_enabled" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##renderer_ray_traced_reflections", tracing.mReflectionsEnabled );
                    ImGui::BeginDisabled( !tracing.mReflectionsEnabled );
                    int samples{ core::as<int>( tracing.mRayGiSamplesPerFrame ) };
                    int bounces{ core::as<int>( tracing.mReflectionMaxBounces ) };
                    RendererControlRow( MKT_LOC( "renderer_indirect_samples_per_frame" ).c_str() );
                    changed |= ImGui::SliderInt( "##rt_reflection_samples", &samples, 1, 8 );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_shared_indirect_sampling_help" ).c_str() );
                    RendererControlRow( MKT_LOC( "renderer_indirect_quality" ).c_str() );
                    changed |= DrawIndirectQuality( "##rt_reflection_quality", tracing.mIndirectQuality );
                    RendererControlRow( MKT_LOC( "renderer_maximum_bounces" ).c_str() );
                    changed |= ImGui::SliderInt( "##rt_reflection_bounces", &bounces, 1, 8 );
                    tracing.mRayGiSamplesPerFrame = core::as<core::u32>( samples );
                    tracing.mReflectionMaxBounces = core::as<core::u32>( bounces );
                    ImGui::EndDisabled();
                    ImGui::EndTable();
                }

                ImGui::EndDisabled();

                // Baked light works on every device; only the live kind needs rays.
                ImGui::BeginDisabled( tracing.mPathTracingEnabled );
                ImGui::SeparatorText( MKT_LOC( "renderer_indirect_light" ).c_str() );

                if ( BeginRendererRows( "IndirectLightSettings" ) ) {
                    RendererControlRow( MKT_LOC( "renderer_indirect_method" ).c_str() );
                    changed |= DrawIndirectMethod( tracing.mIndirectLighting, hybridSupported );
                    ImGui::BeginDisabled( tracing.mIndirectLighting != renderer::IndirectLighting::eRayTraced );
                    RendererControlRow( MKT_LOC( "renderer_indirect_quality" ).c_str() );
                    changed |= DrawIndirectQuality( "##renderer_gi_quality", tracing.mIndirectQuality );
                    ImGui::EndDisabled();

                    // Fast traces nothing for the pixels themselves.
                    ImGui::BeginDisabled( !tracing.TracesIndirectLight() );
                    int samples{ core::as<int>( tracing.mRayGiSamplesPerFrame ) };
                    int bounces{ core::as<int>( tracing.mRayGiMaxBounces ) };
                    RendererControlRow( MKT_LOC( "renderer_indirect_samples_per_frame" ).c_str() );
                    changed |= ImGui::SliderInt( "##renderer_gi_samples_per_frame", &samples, 1, 8 );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_shared_indirect_sampling_help" ).c_str() );
                    RendererControlRow( MKT_LOC( "renderer_gi_indirect_bounces" ).c_str() );
                    changed |= ImGui::SliderInt( "##renderer_gi_indirect_bounces", &bounces, 1, 8 );
                    tracing.mRayGiSamplesPerFrame = core::as<core::u32>( samples );
                    tracing.mRayGiMaxBounces = core::as<core::u32>( bounces );
                    ImGui::EndDisabled();
                    ImGui::EndTable();
                }
                ImGui::EndDisabled();

                ImGui::SeparatorText( MKT_LOC( "renderer_ray_traced_ao" ).c_str() );
                if ( BeginRendererRows( "RayTracedAoSettings" ) ) {
                    ImGui::BeginDisabled( tracing.mPathTracingEnabled );
                    RendererControlRow( MKT_LOC( "renderer_enabled" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##renderer_ray_traced_ao", tracing.mAmbientOcclusionEnabled );
                    ImGui::EndDisabled();
                    int samples{ core::as<int>( tracing.mAoSamplesPerFrame ) };
                    RendererControlRow( MKT_LOC( "renderer_ao_samples" ).c_str() );
                    changed |= ImGui::SliderInt( "##renderer_ao_samples", &samples, 1, 64 );
                    tracing.mAoSamplesPerFrame = core::as<core::u32>( samples );
                    RendererControlRow( MKT_LOC( "renderer_ao_distance" ).c_str() );
                    changed |= DrawFloatProperty( "##renderer_ao_distance", &tracing.mAoMaxDistance, { 0.0f, 10000.0f }, "%.3f", true );
                    RendererControlRow( MKT_LOC( "renderer_ao_cosine" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##renderer_ao_cosine", tracing.mUseCosineWeightedAoSampling );
                    RendererControlRow( MKT_LOC( "renderer_ao_debug" ).c_str() );
                    if ( ImGui::Button( imgui::widget::LocalizedLabel( "renderer_ao_debug", "View ray-traced AO" ).c_str() ) ) {
                        settings.mView.mFinalImage = renderer::FinalImageType::eRayTracedAmbientOcclusion;
                        changed = true;
                    }
                    ImGui::EndTable();
                }
                ImGui::TextWrapped( "%s", MKT_LOC( "renderer_ao_help" ).c_str() );
                ImGui::EndDisabled();

                if ( !supported ) {
                    ImGui::TextWrapped( "%s", MKT_LOC( "renderer_hardware_ray_tracing_is_unavailable_on_this_device_backend" ).c_str() );
                }
                else if ( !hybridSupported ) {
                    ImGui::TextWrapped( "%s", MKT_LOC( "renderer_hybrid_effects_require_the_vulkan_or_d3d12_scene_renderer" ).c_str() );
                }
                if ( const auto &error{ GetDiagnostics( renderer ).GetRayTracingError() }; !error.empty() ) {
                    ImGui::TextWrapped( "%s", error.c_str() );
                }
            }

            if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "renderer_denoising", "Denoising" ).c_str() ) ) {
                changed |= DrawDenoiserSettings( renderer, settings );
            }

            ImGui::SeparatorText( MKT_LOC( "renderer_section_rasterization" ).c_str() );
            if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "renderer_rasterization", "Rasterization" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                ImGui::BeginDisabled( settings.mRayTracing.mPathTracingEnabled );
                ImGui::SeparatorText( MKT_LOC( "renderer_ambient_occlusion" ).c_str() );
                changed |= DrawAmbientOcclusionSettings( settings );

                ImGui::SeparatorText( MKT_LOC( "renderer_shadows" ).c_str() );
                if ( BeginRendererRows( "ShadowSettings" ) ) {
                    int quality{ core::as<int>( settings.mShadowQuality ) };
                    RendererControlRow( MKT_LOC( "renderer_quality" ).c_str() );
                    if ( ImGui::Combo( "##ShadowQuality", &quality, MKT_LOC( "renderer_shadow_qualities" ).c_str() ) ) {
                        settings.mShadowQuality = static_cast<renderer::ShadowMapQuality>( quality );
                        changed = true;
                    }

                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_shadow_quality_help" ).c_str() );
                    int method{ core::as<int>( settings.mShadowMethod ) };
                    RendererControlRow( MKT_LOC( "renderer_shadow_method" ).c_str() );

                    if ( ImGui::Combo( "##ShadowMethod", &method, MKT_LOC( "renderer_shadow_methods" ).c_str() ) ) {
                        settings.mShadowMethod = static_cast<renderer::ShadowMethod>( method );
                        changed = true;
                    }

                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_shadow_method_help" ).c_str() );
                    RendererControlRow( MKT_LOC( "renderer_shadow_distance" ).c_str() );
                    changed |= imgui::widget::Slider( "##ShadowDistance", settings.mShadowDistance, core::float2{ renderer::kMinimumShadowDistance, 700.0f } );

                    RendererControlRow( MKT_LOC( "renderer_cascaded_shadows" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##CascadedShadows", settings.mCascadedShadowsEnabled );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_cascaded_shadows_help" ).c_str() );

                    RendererControlRow( MKT_LOC( "renderer_contact_shadows" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##ContactShadows", settings.mContactShadowsEnabled );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_contact_shadows_help" ).c_str() );

                    ImGui::BeginDisabled( !settings.mContactShadowsEnabled );
                    RendererControlRow( MKT_LOC( "renderer_contact_shadow_length" ).c_str() );
                    changed |= imgui::widget::Slider( "##ContactShadowLength", settings.mContactShadowLength, core::float2{ 0.02f, renderer::kMaximumContactShadow } );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_contact_shadow_length_help" ).c_str() );
                    ImGui::EndDisabled();

                    RendererControlRow( MKT_LOC( "renderer_visualize_cascades" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##VisualizeCascades", settings.mVisualizeCascades );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_scene_tint_red_green_blue_yellow_from_near_to_far" ).c_str() );

                    ImGui::EndTable();
                }

                DrawShadowDiagnostics( GetDiagnostics( renderer ).GetShadowDiagnostics() );

                ImGui::SeparatorText( MKT_LOC( "renderer_transparency_title" ).c_str() );

                // Order-independent transparency runs in single-sampled raster views; MSAA and path
                // tracing keep sorted transparency ( the path tracer is exact ).
                if ( BeginRendererRows( "TransparencySettings" ) ) {
                    auto &transparency{ settings.mTransparency };
                    int method{ core::as<int>( transparency.mMethod ) };
                    RendererControlRow( MKT_LOC( "renderer_transparency_method" ).c_str() );

                    if ( ImGui::Combo( "##transparency_method", &method, MKT_LOC( "renderer_transparency_methods" ).c_str() ) ) {
                        transparency.mMethod = static_cast<renderer::TransparencyMethod>( method );
                        changed = true;
                    }

                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_transparency_method_help" ).c_str() );

                    const bool orderIndependent{ transparency.mMethod == renderer::TransparencyMethod::eOrderIndependent };
                    ImGui::BeginDisabled( !orderIndependent );

                    // Cell size and slices change the graph: applied when released.
                    RendererControlRow( MKT_LOC( "renderer_transparency_cell_size" ).c_str() );
                    changed |= ApplyOnRelease( "TransparencyCellSize", transparency.mCellSize, []( int &size ) {
                        return ImGui::SliderInt( "##transparency_cell_size", &size, core::as<int>( renderer::kTransparencyMinimumCellSize ),
                            core::as<int>( renderer::kTransparencyMaximumCellSize ), "%d px" );
                    } );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_transparency_cell_size_help" ).c_str() );
                    RendererControlRow( MKT_LOC( "renderer_transparency_slices" ).c_str() );
                    changed |= ApplyOnRelease( "TransparencySlices", transparency.mSlices, []( int &slices ) {
                        return ImGui::SliderInt( "##transparency_slices", &slices, core::as<int>( renderer::kTransparencyMinimumSlices ),
                            core::as<int>( renderer::kTransparencyMaximumSlices ) );
                    } );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_transparency_slices_help" ).c_str() );

                    RendererControlRow( MKT_LOC( "renderer_transparency_max_distance" ).c_str() );
                    changed |= imgui::widget::Slider( "##transparency_max_distance", transparency.mMaxDistance, core::float2{ 1.0f, 2000.0f }, "%.0f m" );
                    RendererControlRow( MKT_LOC( "renderer_transparency_colored" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##transparency_colored", transparency.mColored );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "renderer_transparency_colored_help" ).c_str() );

                    int debugView{ core::as<int>( transparency.mDebugView ) };
                    RendererControlRow( MKT_LOC( "renderer_transparency_debug_view" ).c_str() );

                    if ( ImGui::Combo( "##transparency_debug_view", &debugView, MKT_LOC( "renderer_transparency_debug_views" ).c_str() ) ) {
                        transparency.mDebugView = static_cast<renderer::TransparencyDebugView>( debugView );
                        changed = true;
                    }

                    ImGui::EndDisabled();
                    ImGui::EndTable();

                    const renderer::TransparencyLayout layout{ .mOrderIndependent = orderIndependent, .mCellSize = transparency.mCellSize,
                        .mSlices = transparency.mSlices, .mColored = transparency.mColored };
                    const auto megabytes{ core::as<core::f64>( renderer::GetTransparencyGridBytes( settings.mResolution, layout ) ) / ( 1024.0 * 1024.0 ) };

                    if ( orderIndependent ) {
                        ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "renderer_transparency_memory" ).c_str() ), megabytes ).c_str() );
                    }

                    if ( orderIndependent && settings.mAntiAliasing == renderer::AntiAliasing::eMsaa ) {
                        ImGui::TextWrapped( "%s", MKT_LOC( "renderer_transparency_msaa" ).c_str() );
                    }
                }

                ImGui::SeparatorText( MKT_LOC( "renderer_ssr_title" ).c_str() );
                const bool replaced{ settings.mRayTracing.mPathTracingEnabled || settings.mRayTracing.mReflectionsEnabled };
                ImGui::BeginDisabled( replaced );
                if ( BeginRendererRows( "ScreenSpaceReflectionSettings" ) ) {
                    auto &reflections{ settings.mScreenSpaceReflections };
                    RendererControlRow( MKT_LOC( "renderer_enabled" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##ssr_enabled", reflections.mEnabled );
                    ImGui::BeginDisabled( !reflections.mEnabled );
                    RendererControlRow( MKT_LOC( "renderer_ssr_half_resolution" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##ssr_half_resolution", reflections.mHalfResolution );

                    int steps{ core::as<int>( reflections.mMaxSteps ) };
                    int samples{ core::as<int>( reflections.mSpatialSamples ) };
                    RendererControlRow( MKT_LOC( "renderer_ssr_max_steps" ).c_str() );
                    changed |= ImGui::SliderInt( "##ssr_max_steps", &steps, 16, 256 );
                    RendererControlRow( MKT_LOC( "renderer_ssr_spatial_samples" ).c_str() );
                    changed |= ImGui::SliderInt( "##ssr_spatial_samples", &samples, 1, 16 );
                    reflections.mMaxSteps = core::as<core::u32>( steps );
                    reflections.mSpatialSamples = core::as<core::u32>( samples );
                    RendererControlRow( MKT_LOC( "renderer_ssr_max_distance" ).c_str() );
                    changed |= imgui::widget::Slider( "##ssr_max_distance", reflections.mMaxDistance, core::float2{ 0.1f, 200.0f }, "%.1f m" );
                    RendererControlRow( MKT_LOC( "renderer_ssr_thickness" ).c_str() );
                    changed |= imgui::widget::Slider( "##ssr_thickness", reflections.mThickness, core::float2{ 0.005f, 1.0f }, "%.3f m" );
                    RendererControlRow( MKT_LOC( "renderer_ssr_max_roughness" ).c_str() );
                    changed |= imgui::widget::Slider( "##ssr_max_roughness", reflections.mMaxRoughness, core::float2{ 0.05f, 1.0f }, "%.2f" );
                    RendererControlRow( MKT_LOC( "renderer_ssr_history_weight" ).c_str() );
                    changed |= imgui::widget::Slider( "##ssr_history_weight", reflections.mHistoryWeight, core::float2{ 0.0f, 0.98f }, "%.2f" );
                    RendererControlRow( MKT_LOC( "renderer_ssr_sampling_bias" ).c_str() );
                    changed |= imgui::widget::Slider( "##ssr_sampling_bias", reflections.mSamplingBias, core::float2{ 0.0f, 0.9f }, "%.2f" );
                    RendererControlRow( MKT_LOC( "renderer_intensity" ).c_str() );
                    changed |= imgui::widget::Slider( "##ssr_intensity", reflections.mIntensity, core::float2{ 0.0f, 1.0f }, "%.2f" );
                    ImGui::EndDisabled();
                    ImGui::EndTable();
                }
                ImGui::EndDisabled();
                ImGui::TextWrapped( "%s", MKT_LOC( replaced ? "renderer_ssr_replaced" : "renderer_ssr_help" ).c_str() );
                ImGui::EndDisabled();
                if ( settings.mRayTracing.mPathTracingEnabled ) {
                    ImGui::TextDisabled( "%s", MKT_LOC( "renderer_available_in_raster_rendering" ).c_str() );
                }
            }

            // Geometry culling is rasterization's.
            imgui::widget::DrawNode( MKT_LOC( "renderer_culling" ).c_str(), [this]() -> void {
                auto settings{ mEditorState->mEditorRenderer->GetSettings() };

                if ( BeginRendererRows( "FrustumCullingSettings" ) ) {
                    RendererControlRow( MKT_LOC( "renderer_enable_frustum_culling" ).c_str() );
                    if ( imgui::widget::ToggleSwitch( "##renderer_enable_frustum_culling", settings.mFrustumCullingEnabled ) ) {
                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }

                    ImGui::SameLine();
                    imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_disable_to_check_whether_camera_frustum_tests_are_hiding_geometry" ).c_str() );

                    RendererControlRow( MKT_LOC( "renderer_hiz_occlusion_culling" ).c_str() );
                    ImGui::BeginDisabled( settings.mRayTracing.mPathTracingEnabled );
                    if ( imgui::widget::ToggleSwitch( "##renderer_hiz_occlusion_culling", settings.mOcclusionCullingEnabled ) ) {
                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_hiz_occlusion_culling_help" ).c_str() );

                    RendererControlRow( MKT_LOC( "renderer_lod_error" ).c_str() );
                    ImGui::BeginDisabled( settings.mRayTracing.mPathTracingEnabled );
                    if ( imgui::widget::Slider( "##renderer_lod_error", settings.mLodError, core::float2{ 0.0f, renderer::kMaximumLodError } ) ) {
                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }
                    ImGui::SameLine();
                    imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_lod_error_help" ).c_str() );

                    RendererControlRow( MKT_LOC( "renderer_freeze_lods" ).c_str() );
                    if ( imgui::widget::ToggleSwitch( "##renderer_freeze_lods", settings.mView.mFreezeLods ) ) {
                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_freeze_lods_help" ).c_str() );

                    if ( DrawVirtualGeometry( settings ) ) {
                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }

                    // Applied every frame by the frame graph; no rebuild.
                    RendererControlRow( MKT_LOC( "renderer_async_compute" ).c_str() );
                    if ( imgui::widget::ToggleSwitch( "##renderer_async_compute", settings.mAsyncComputeEnabled ) ) {
                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }
                    ImGui::SameLine();
                    imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_async_compute_help" ).c_str() );

                    // Applied every frame by the frame graph; no rebuild.
                    RendererControlRow( MKT_LOC( "renderer_merge_read_barriers" ).c_str() );
                    if ( imgui::widget::ToggleSwitch( "##renderer_merge_read_barriers", settings.mReadBarrierMergingEnabled ) ) {
                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }
                    ImGui::SameLine();
                    imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_merge_read_barriers_help" ).c_str() );

                    // Applied every frame by the frame graph; no rebuild.
                    RendererControlRow( MKT_LOC( "renderer_group_pass_barriers" ).c_str() );
                    if ( imgui::widget::ToggleSwitch( "##renderer_group_pass_barriers", settings.mBarrierGroupingEnabled ) ) {
                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }
                    ImGui::SameLine();
                    imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_group_pass_barriers_help" ).c_str() );

                    // Applied every frame by the frame graph; no rebuild.
                    RendererControlRow( MKT_LOC( "renderer_reorder_passes" ).c_str() );
                    if ( imgui::widget::ToggleSwitch( "##renderer_reorder_passes", settings.mPassReorderingEnabled ) ) {
                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }
                    ImGui::SameLine();
                    imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_reorder_passes_help" ).c_str() );

                    // Applied every frame by the frame graph; rebuilds the pass order.
                    RendererControlRow( MKT_LOC( "renderer_group_workloads" ).c_str() );
                    if ( imgui::widget::ToggleSwitch( "##renderer_group_workloads", settings.mWorkloadBatchingEnabled ) ) {
                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }
                    ImGui::SameLine();
                    imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_group_workloads_help" ).c_str() );

                    // Applied every frame by the frame graph; no rebuild.
                    RendererControlRow( MKT_LOC( "renderer_fine_grained_barriers" ).c_str() );
                    if ( imgui::widget::ToggleSwitch( "##renderer_fine_grained_barriers", settings.mFineGrainedBarriersEnabled ) ) {
                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }
                    ImGui::SameLine();
                    imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_fine_grained_barriers_help" ).c_str() );

                    RendererControlRow( MKT_LOC( "renderer_visualize_main_camera_frustum" ).c_str() );
                    if ( imgui::widget::ToggleSwitch( "##renderer_visualize_main_camera_frustum", settings.mVisualizeFrustum ) ) {
                        if ( settings.mVisualizeFrustum ) {
                            settings.mView.mFinalImage = renderer::FinalImageType::eTonemap_Output;
                        }

                        mEditorState->mEditorRenderer->ApplySettings( settings );
                    }

                    ImGui::SameLine();
                    imgui::widget::MakeHelpPopUp( MKT_LOC( "renderer_scene_view_only_green_intersecting_draw_bounds_red_outside_amber" ).c_str() );

                    ImGui::EndTable();
                }

                if ( !mEditorState->mGameCamera ) {
                    ImGui::TextWrapped( "%s", MKT_LOC( "renderer_set_an_active_camera_as_main_camera_in_the_inspector" ).c_str() );
                }
            } );

            ImGui::SeparatorText( MKT_LOC( "renderer_section_features" ).c_str() );
            if ( ImGui::CollapsingHeader( MKT_LOC( "renderer_infinite_grid" ).c_str() ) ) {
                auto &grid{ settings.mInfiniteGrid };
                auto &visible{ mEditorState->mViewSettings.mShowGrid };

                if ( BeginRendererRows( "InfiniteGridSettings" ) ) {
                    RendererControlRow( MKT_LOC( "renderer_enabled" ).c_str() );
                    // The scene view applies it every frame ( EditorLayer::RenderScene ).
                    imgui::widget::ToggleSwitch( "##infinite_grid_enabled", visible );

                    ImGui::BeginDisabled( !visible );
                    RendererControlRow( MKT_LOC( "renderer_grid_cell_size" ).c_str() );
                    changed |= DrawFloatProperty( "##grid_cell_size", &grid.mCellSize, { 0.01f, 10000.0f }, "%.2f m", true );
                    RendererControlRow( MKT_LOC( "renderer_grid_opacity" ).c_str() );
                    changed |= DrawFloatProperty( "##grid_opacity", &grid.mOpacity, { 0.0f, 1.0f }, "%.2f", true );
                    RendererControlRow( MKT_LOC( "renderer_grid_line_width" ).c_str() );
                    changed |= DrawFloatProperty( "##grid_line_width", &grid.mLineWidth, { 0.5f, 4.0f }, "%.1f px", true );
                    RendererControlRow( MKT_LOC( "renderer_grid_axis_width" ).c_str() );
                    changed |= DrawFloatProperty( "##grid_axis_width", &grid.mAxisWidth, { 0.5f, 8.0f }, "%.1f px", true );

                    // Keep the conventional world-axis colors beside each toggle.
                    ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eAxisX ) );
                    RendererControlRow( MKT_LOC( "renderer_grid_x_axis" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##grid_x_axis", grid.mShowXAxis );
                    ImGui::PopStyleColor();
                    ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eAxisY ) );
                    RendererControlRow( MKT_LOC( "renderer_grid_y_axis" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##grid_y_axis", grid.mShowYAxis );
                    ImGui::PopStyleColor();
                    ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eAxisZ ) );
                    RendererControlRow( MKT_LOC( "renderer_grid_z_axis" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##grid_z_axis", grid.mShowZAxis );
                    ImGui::PopStyleColor();
                    ImGui::EndDisabled();
                    ImGui::EndTable();
                }
            }

            if ( ImGui::CollapsingHeader( MKT_LOC( "renderer_fog_title" ).c_str() ) && BeginRendererRows( "FogSettings" ) ) {
                int quality{ static_cast<int>( settings.mFogQuality ) };

                RendererControlRow( MKT_LOC( "renderer_quality" ).c_str() );
                if ( ImGui::Combo( "##renderer_fog_quality", &quality, MKT_LOC( "renderer_fog_qualities" ).c_str() ) ) {
                    settings.mFogQuality = static_cast<renderer::FogQuality>( quality );
                    changed = true;
                }

                imgui::widget::TooltipText( MKT_LOC( "renderer_fog_quality_tooltip" ) );
                ImGui::EndTable();
            }

            if ( ImGui::CollapsingHeader( MKT_LOC( "renderer_clouds_title" ).c_str() ) ) {
                const bool pathTracing{ settings.mRayTracing.mPathTracingEnabled };
                ImGui::BeginDisabled( pathTracing );
                if ( BeginRendererRows( "CloudSettings" ) ) {
                    auto &clouds{ settings.mClouds };
                    RendererControlRow( MKT_LOC( "renderer_enabled" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##clouds_enabled", clouds.mEnabled );
                    ImGui::BeginDisabled( !clouds.mEnabled );
                    int traceResolution{ core::as<int>( clouds.mTraceResolution ) };
                    RendererControlRow( MKT_LOC( "renderer_clouds_trace_resolution" ).c_str() );
                    changed |= ImGui::Combo( "##clouds_trace_resolution", &traceResolution, MKT_LOC( "renderer_clouds_trace_resolution_options" ).c_str() );
                    clouds.mTraceResolution = static_cast<renderer::CloudTraceResolution>( traceResolution );

                    ImGui::BeginDisabled( clouds.mTraceResolution != renderer::CloudTraceResolution::eNearQuarter );
                    RendererControlRow( MKT_LOC( "renderer_clouds_layer_distance" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_layer_distance", clouds.mLayerDistance, core::float2{ 50.0f, 5000.0f }, "%.0f m" );
                    ImGui::EndDisabled();

                    RendererControlRow( MKT_LOC( "renderer_clouds_shadows" ).c_str() );
                    changed |= imgui::widget::ToggleSwitch( "##clouds_surface_shadows", clouds.mCastSurfaceShadows );

                    RendererControlRow( "Packed distance field" );
                    changed |= imgui::widget::ToggleSwitch( "##clouds_distance_field", clouds.mDistanceFieldEnabled );
                    RendererControlRow( "Edge darkening" );
                    changed |= DrawFloatProperty( "##clouds_mEdgeDarkening", &clouds.mEdgeDarkening, { 0.0f, 1.0f }, "%.2f", true );
                    RendererControlRow( "Inner glow" );
                    changed |= DrawFloatProperty( "##clouds_mInnerGlow", &clouds.mInnerGlow, { 0.0f, 1.0f }, "%.2f", true );
                    RendererControlRow( MKT_LOC( "renderer_clouds_edge_sharpness" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_edge_sharpness", clouds.mEdgeSharpness, core::float2{ 0.0f, 1.0f }, "%.2f" );
                    RendererControlRow( MKT_LOC( "renderer_clouds_base_flatness" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_base_flatness", clouds.mBaseFlatness, core::float2{ 0.0f, 1.0f }, "%.2f" );
                    RendererControlRow( MKT_LOC( "renderer_clouds_base_darkness" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_base_darkness", clouds.mBaseDarkness, core::float2{ 0.0f, 1.0f }, "%.2f" );
                    RendererControlRow( "Detail mip bias" );
                    changed |= DrawFloatProperty( "##clouds_mDetailMipBias", &clouds.mDetailMipBias, { -2.0f, 2.0f }, "%.2f", true );
                    RendererControlRow( "Animated jitter range" );
                    changed |= DrawFloatProperty( "##clouds_mAnimatedJitterDistance", &clouds.mAnimatedJitterDistance, { 0.0f, 2000.0f }, "%.0f m", true );

                    int resolution{ clouds.mFieldResolution <= 64 ? 0 : clouds.mFieldResolution <= 128 ? 1
                                                                                                       : 2 };
                    int steps{ core::as<int>( clouds.mMaxSteps ) };
                    int sunSteps{ core::as<int>( clouds.mSunSteps ) };
                    int debug{ core::as<int>( clouds.mDebugView ) };
                    RendererControlRow( MKT_LOC( "renderer_clouds_field_resolution" ).c_str() );
                    changed |= ImGui::Combo( "##clouds_field_resolution", &resolution,
                        "64 x 32 x 64\0"
                        "128 x 64 x 128\0"
                        "256 x 128 x 256\0" );
                    clouds.mFieldResolution = 64u << resolution;
                    RendererControlRow( MKT_LOC( "renderer_clouds_view_steps" ).c_str() );
                    changed |= ImGui::SliderInt( "##clouds_view_steps", &steps, 32, 512 );
                    RendererControlRow( MKT_LOC( "renderer_clouds_light_steps" ).c_str() );
                    changed |= ImGui::SliderInt( "##clouds_light_steps", &sunSteps, 4, 64 );
                    clouds.mMaxSteps = core::as<core::u32>( steps );
                    clouds.mSunSteps = core::as<core::u32>( sunSteps );
                    RendererControlRow( MKT_LOC( "renderer_clouds_step_length" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_step_length", clouds.mStepLength, core::float2{ .5f, 128.0f }, "%.1f m" );
                    RendererControlRow( MKT_LOC( "renderer_clouds_max_distance" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_max_distance", clouds.mMaxDistance, core::float2{ 100.0f, 200000.0f }, "%.0f m" );
                    RendererControlRow( MKT_LOC( "renderer_clouds_detail" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_detail", clouds.mDetailStrength, core::float2{ 0.0f, 2.0f }, "%.2f" );
                    RendererControlRow( MKT_LOC( "renderer_clouds_scattering" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_scattering", clouds.mMultipleScattering, core::float2{ 0.0f, .9f }, "%.2f" );
                    RendererControlRow( MKT_LOC( "renderer_clouds_ambient" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_ambient", clouds.mAmbientIntensity, core::float2{ 0.0f, 4.0f }, "%.2f" );
                    RendererControlRow( MKT_LOC( "renderer_clouds_history" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_history", clouds.mHistoryWeight, core::float2{ 0.0f, .98f }, "%.2f" );
                    RendererControlRow( MKT_LOC( "renderer_clouds_debug" ).c_str() );
                    changed |= ImGui::Combo( "##clouds_debug", &debug, MKT_LOC( "renderer_clouds_debug_options" ).c_str() );
                    clouds.mDebugView = static_cast<renderer::CloudsDebugView>( debug );

                    // Each model switches one improvement back to the earlier behaviour, to compare them.
                    const auto modelCombo{ [&]( core::cstr label, core::cstr id, core::cstr options, auto &value ) {
                        int index{ core::as<int>( value ) };
                        RendererControlRow( MKT_LOC( label ).c_str() );
                        changed |= ImGui::Combo( id, &index, MKT_LOC( options ).c_str() );
                        value = static_cast<std::remove_reference_t<decltype( value )>>( index );
                    } };

                    modelCombo( "renderer_clouds_phase_model", "##clouds_phase_model", "renderer_clouds_phase_model_options", clouds.mPhaseModel );
                    modelCombo( "renderer_clouds_ambient_model", "##clouds_ambient_model", "renderer_clouds_ambient_model_options", clouds.mAmbientModel );
                    modelCombo( "renderer_clouds_aerial_model", "##clouds_aerial_model", "renderer_clouds_aerial_model_options", clouds.mAerialModel );
                    modelCombo( "renderer_clouds_jitter_model", "##clouds_jitter_model", "renderer_clouds_jitter_model_options", clouds.mJitterModel );

                    RendererControlRow( MKT_LOC( "renderer_clouds_near_detail" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_near_detail", clouds.mNearDetailFootprint, core::float2{ 0.01f, 1.0f }, "%.2f m" );
                    RendererControlRow( MKT_LOC( "renderer_clouds_split_distance" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_split_distance", clouds.mSplitDistance, core::float2{ 0.0f, 50000.0f }, "%.0f m" );

                    // 256 to 2048 texels per cascade side.
                    int shadowResolution{ clouds.mShadowMapResolution <= 256 ? 0 : clouds.mShadowMapResolution <= 512 ? 1 : clouds.mShadowMapResolution <= 1024 ? 2 : 3 };
                    RendererControlRow( MKT_LOC( "renderer_clouds_shadow_resolution" ).c_str() );
                    changed |= ImGui::Combo( "##clouds_shadow_resolution", &shadowResolution, "256\0" "512\0" "1024\0" "2048\0" );
                    clouds.mShadowMapResolution = 256u << shadowResolution;
                    RendererControlRow( MKT_LOC( "renderer_clouds_shadow_range" ).c_str() );
                    changed |= imgui::widget::Slider( "##clouds_shadow_range", clouds.mShadowMapRange, core::float2{ 250.0f, 20000.0f }, "%.0f m" );
                    ImGui::EndDisabled();
                    ImGui::EndTable();
                }
                ImGui::EndDisabled();
                ImGui::TextWrapped( "%s", MKT_LOC( pathTracing ? "renderer_clouds_path_help" : "renderer_clouds_help" ).c_str() );
            }

            if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "renderer_entity_selection_outline", "Entity selection outline" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                if ( BeginRendererRows( "OutlineSettings" ) ) {
                    RendererControlRow( MKT_LOC( "renderer_width" ).c_str() );
                    changed |= imgui::widget::Slider( "##renderer_width", settings.mSelectionOutlineWidth, core::float2{ renderer::kMinOutlineWidth, renderer::kMaxOutlineWidth }, "%.1f px" );
                    RendererControlRow( MKT_LOC( "outline_fade" ).c_str() );
                    changed |= imgui::widget::Slider( "##renderer_outline_fade", settings.mSelectionOutlineFade, core::float2{ 0.0f, 1.0f }, "%.2f" );
                    imgui::widget::ItemTooltip( "%s", MKT_LOC( "outline_fade_help" ).c_str() );
                    RendererControlRow( MKT_LOC( "renderer_color" ).c_str() );
                    changed |= ImGui::ColorEdit4( "##renderer_color", &settings.mSelectionOutlineColor.x,
                        ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_DisplayRGB );

                    ImGui::EndTable();
                }

                ImGui::TextDisabled( MKT_LOC( "renderer_applied_to_the_selected_entity_and_its_highlighted_hierarchy" ).c_str() );
            }

            if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "renderer_cinematic_depth_of_field", "Cinematic depth of field" ).c_str() ) ) {
                ImGui::PushID( "CinematicDoF" );
                ImGui::BeginDisabled( settings.mRayTracing.mPathTracingEnabled );

                if ( BeginRendererRows( "DepthOfFieldSettings" ) ) {
                    int quality{ static_cast<int>( settings.mDepthOfFieldQuality ) };

                    RendererControlRow( MKT_LOC( "renderer_quality" ).c_str() );
                    if ( ImGui::Combo( "##renderer_quality", &quality, MKT_LOC( "renderer_off_low_medium_high_cinematic" ).c_str() ) ) {
                        settings.mDepthOfFieldQuality = static_cast<renderer::DepthOfFieldQuality>( quality );
                        changed = true;
                    }

                    mikoto::imgui::widget::ItemTooltip( MKT_LOC( "renderer_controls_aperture_sampling_higher_settings_improve_bokeh_at_a_greater" ).c_str() );

                    ImGui::BeginDisabled( settings.mDepthOfFieldQuality == renderer::DepthOfFieldQuality::eOff );

                    RendererControlRow( MKT_LOC( "renderer_visualize_focus_layers" ).c_str() );
                    if ( imgui::widget::ToggleSwitch( "##renderer_visualize_focus_layers", settings.mVisualizeDepthOfField ) ) {
                        changed = true;

                        if ( settings.mVisualizeDepthOfField ) {
                            settings.mView.mFinalImage = renderer::FinalImageType::eTonemap_Output;
                        }
                    }

                    mikoto::imgui::widget::ItemTooltip( MKT_LOC( "renderer_shows_the_camera_s_circle_of_confusion_before_blur_brightness" ).c_str() );

                    ImGui::EndDisabled();
                    ImGui::EndTable();
                }

                if ( settings.mVisualizeDepthOfField ) {
                    ImGui::TextColored( ImVec4{ 0.2f, 1.0f, 0.2f, 1.0f }, "%s", MKT_LOC( "renderer_green_foreground" ).c_str() );
                    ImGui::TextColored( ImVec4{ 0.3f, 0.5f, 1.0f, 1.0f }, "%s", MKT_LOC( "renderer_blue_background" ).c_str() );
                    ImGui::TextUnformatted( MKT_LOC( "renderer_black_in_focus" ).c_str() );
                }

                ImGui::EndDisabled();

                ImGui::Spacing();
                ImGui::TextWrapped( "%s", MKT_LOC( "renderer_enable_dof_and_edit_the_lens_in_the_camera_inspector" ).c_str() );

                if ( settings.mRayTracing.mPathTracingEnabled ) {
                    ImGui::TextDisabled( "%s", MKT_LOC( "renderer_available_in_raster_rendering" ).c_str() );
                }

                ImGui::PopID();
            }

            if ( changed ) {
                GetPicking( renderer ).CancelPick();
                renderer.ApplySettings( settings );
                mEditorState->mResolution = settings.mResolution;
            }
        }

        imgui::widget::DrawNode( MKT_LOC( "renderer_tone_mapping" ).c_str(), [this]() -> void {
            const auto scene{ mEditorState->mActiveScene };

            if ( !scene ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "renderer_open_a_scene_to_configure_tone_mapping" ).c_str() );
                return;
            }

            // renderer::ToneMapper order.
            const eastl::array<core::cstr, 7> names{
                MKT_LOC( "renderer_aces_fitted" ).c_str(), MKT_LOC( "renderer_linear_clamp" ).c_str(), "Reinhard", "Uncharted 2", "Khronos PBR Neutral", "AgX",
                "Gran Turismo 7"
            };
            const eastl::array<core::cstr, 7> descriptions{
                MKT_LOC( "renderer_filmic_contrast_with_compressed_highlights" ).c_str(),
                MKT_LOC( "renderer_applies_exposure_and_clamps_highlights_useful_for_comparison" ).c_str(),
                MKT_LOC( "renderer_smoothly_compresses_each_color_channel_as_brightness_increases" ).c_str(),
                MKT_LOC( "renderer_filmic_curve_normalized_against_a_reference_white_point" ).c_str(),
                MKT_LOC( "renderer_preserves_color_through_the_midtones_and_compresses_bright_highlights" ).c_str(),
                MKT_LOC( "renderer_agx_description" ).c_str(),
                MKT_LOC( "renderer_gran_turismo_description" ).c_str()
            };
            core::i32 selected{ static_cast<core::i32>( scene->GetToneMapping() ) };

            if ( BeginRendererRows( "ToneMappingSettings" ) ) {
                RendererControlRow( MKT_LOC( "renderer_tone_mapper" ).c_str() );
                if ( ImGui::Combo( "##ToneMapping", &selected, names.data(), static_cast<core::i32>( names.size() ) ) ) {
                    const auto type{ static_cast<renderer::ToneMapper>( selected ) };
                    // The scene owns the choice: it survives save, load and the Play snapshot,
                    // and every renderer of the scene reads it.
                    EditSceneSettings( *mEditorState, MKT_LOC( "undo_tone_mapping" ), [type]( scene::World &world ) {
                        world.SetToneMapping( type );
                    } );
                }

                // The display output belongs to the renderer, not the scene: it describes the screen.
                auto settings{ mEditorState->mEditorRenderer->GetSettings() };
                auto &display{ settings.mDisplay };
                core::i32 encoding{ static_cast<core::i32>( display.mEncoding ) };
                bool displayChanged{};

                RendererControlRow( MKT_LOC( "renderer_display_output" ).c_str() );
                if ( ImGui::Combo( "##renderer_display_output", &encoding, MKT_LOC( "renderer_display_outputs" ).c_str() ) ) {
                    display.mEncoding = static_cast<renderer::DisplayEncoding>( encoding );
                    displayChanged = true;
                }
                imgui::widget::TooltipText( MKT_LOC( "renderer_display_output_tooltip" ) );

                ImGui::BeginDisabled( display.mEncoding != renderer::DisplayEncoding::ePq );
                RendererControlRow( MKT_LOC( "renderer_paper_white" ).c_str() );
                displayChanged |= ImGui::SliderFloat( "##renderer_paper_white", &display.mPaperWhite, kMinPaperWhiteNits, kMaxPaperWhiteNits, "%.0f nits" );
                RendererControlRow( MKT_LOC( "renderer_peak_brightness" ).c_str() );
                displayChanged |= ImGui::SliderFloat( "##renderer_peak_brightness", &display.mPeak, kMinPeakNits, kMaxPeakNits, "%.0f nits" );
                ImGui::EndDisabled();

                if ( displayChanged ) {
                    display.mPeak = glm::max( display.mPeak, display.mPaperWhite );
                    mEditorState->mEditorRenderer->ApplySettings( settings );
                }

                ImGui::EndTable();
            }

            ImGui::TextWrapped( "%s", descriptions[static_cast<core::usize>( selected )] );
            ImGui::TextDisabled( "%s", MKT_LOC( "renderer_exposure_and_gamma_follow_the_active_camera" ).c_str() );
            ImGui::TextWrapped( "%s", MKT_LOC( "renderer_view_the_default_output_to_compare_operators_saved_with_the" ).c_str() );
        } );
        imgui::widget::DrawNode( MKT_LOC( "renderer_bloom" ).c_str(), [this]() -> void {
            auto settings{ mEditorState->mEditorRenderer->GetSettings() };
            auto &bloom{ settings.mBloom };
            bool changed{};

            if ( BeginRendererRows( "BloomSettings" ) ) {
                changed |= DrawBloomRows( bloom, RendererControlRow );
                ImGui::EndTable();
            }

            if ( changed ) {
                mEditorState->mEditorRenderer->ApplySettings( settings );
            }

            if ( bloom.mMethod == renderer::BloomMethod::eGlow ) {
                ImGui::TextWrapped( "%s", MKT_LOC( "renderer_bloom_uses_emissive_materials_with_enable_bloom_checked_intensity_sets" ).c_str() );
            }
        } );

        mUndoGesture.End( mEditorState->mUndo, capture, [this]( eastl::string before, eastl::string after ) {
            RecordProjectSettings( *mEditorState, eastl::move( before ), eastl::move( after ) );
        } );

        ImGui::End();
    }
}// namespace mikoto::editor
