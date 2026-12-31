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


#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Core/String.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/RendererRows.hh>
#include <Application/RendererTools.hh>
#include <Application/RendererTopics.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/SunShadowModule.hh>
#include <Renderer/RayTracing/RayTracing.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr f32 kLongestShadowDistance{ 700.0f };
    static constexpr f32 kShortestContactShadow{ 0.02f };
    static constexpr f32 kLongestOcclusionRay{ 10000.0f };
    static constexpr f32 kMegabyte{ 1024.0f * 1024.0f };

    static constexpr SettingCountRange kIndirectSamples{ .mMinimum = 1, .mMaximum = 8 };
    static constexpr SettingCountRange kIndirectBounces{ .mMinimum = 1, .mMaximum = 8 };

    static constexpr eastl::array<SettingOption, 3> kIndirectQualities{
        SettingOption{ .mKey = "renderer_indirect_quality_fast", .mHelpKey = "renderer_indirect_quality_fast_help" },
        SettingOption{ .mKey = "renderer_indirect_quality_balanced", .mHelpKey = "renderer_indirect_quality_balanced_help" },
        SettingOption{ .mKey = "renderer_indirect_quality_best", .mHelpKey = "renderer_indirect_quality_best_help" },
    };

    // =================================================
    // Shadows

    auto GetShadowState( const RendererTopicContext &context ) -> eastl::string {
        const auto &settings{ context.mSettings };

        if ( context.mMode == RendererMode::eCompatibility ) {
            return {};
        }

        return MKT_LOC( settings.mQuality.mRayTracedShadows ? "renderer_state_rays" :
                        settings.mShadowMethod == ShadowMethod::eVirtual ? "renderer_state_virtual" : "renderer_state_maps" );
    }

    static auto DrawShadowCoverage( const ShadowDiagnostics &shadows ) -> void {
        if ( !BeginNumberTable( "ShadowCoverage", 3 ) ) {
            return;
        }

        ImGui::TableSetupColumn( MKT_LOC( "renderer_shadow_coverage" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 2.0f );
        ImGui::TableSetupColumn( MKT_LOC( "renderer_active_lights" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( MKT_LOC( "renderer_mapped_lights" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
        DrawNumberTitles();

        constexpr eastl::array kTypes{ "renderer_directional", "renderer_point", "renderer_spot", "renderer_area_light" };

        for ( usize type{}; type < kTypes.size(); ++type ) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextWrapped( "%s", MKT_LOC( kTypes[type] ).c_str() );

            ImGui::TableNextColumn();
            RendererMetricValue( string::Format( "{}", shadows.mActiveLights[type] ).c_str() );
            ImGui::TableNextColumn();
            RendererMetricValue( string::Format( "{}", shadows.mMappedLights[type] ).c_str() );
        }

        EndNumberTable();
    }

    static auto DrawShadowWork( const ShadowDiagnostics &shadows ) -> void {
        if ( !BeginRendererRows( "ShadowSubmissions" ) ) {
            return;
        }

        RendererMetricRow( MKT_LOC( "renderer_shadow_depth_maps_label" ).c_str(), string::Format( "{}", shadows.mSubmittedMaps ).c_str() );
        RendererMetricRow( MKT_LOC( "renderer_shadow_batches_per_map_label" ).c_str(), string::Format( "{}", shadows.mCasterBatches ).c_str() );
        RendererMetricRow( MKT_LOC( "renderer_shadow_batches_label" ).c_str(), string::Format( "{}", shadows.mSubmittedBatches ).c_str() );
        RendererMetricRow( MKT_LOC( "renderer_shadow_maps_kept" ).c_str(), string::Format( "{}", shadows.mKeptMaps ).c_str() );

        // Texels of the sun's maps at a few distances: how fine a shadow's edge can be there.
        for ( const auto distance: { 2.0f, 10.0f, 50.0f } ) {
            const auto &ends{ shadows.mCascadeEnds };
            const auto cascade{ eastl::find_if( ends.begin(), ends.end(), [&]( const f32 end ) { return end >= distance; } ) };

            if ( cascade != ends.end() ) {
                const auto centimeters{ shadows.mCascadeTexels[static_cast<usize>( cascade - ends.begin() )] * 100.0f };
                RendererMetricRow( string::Format( fmt::runtime( MKT_LOC( "renderer_shadow_texel_at" ).c_str() ), static_cast<int>( distance ) ).c_str(),
                    string::Format( "{:.1f} cm", centimeters ).c_str() );
            }
        }

        if ( shadows.mPages.mCapacity > 0 ) {
            RendererMetricRow( MKT_LOC( "renderer_shadow_pages_wanted" ).c_str(), string::Format( "{} / {}", shadows.mPages.mWanted, shadows.mPages.mCapacity ).c_str() );
            RendererMetricRow( MKT_LOC( "renderer_shadow_pages_drawn" ).c_str(), string::Format( "{}", shadows.mPages.mDrawn ).c_str() );
        }

        EndNumberTable();
    }

    static auto DrawShadowNumbers( SettingsForm &form, const ISceneRenderer &renderer ) -> void {
        form.Heading( "renderer_shadow_submissions" );
        form.Note( MKT_LOC( "renderer_shadow_maps_require_cast_shadows_on_the_light_up_to" ) );
        form.Block( [&] {
            const auto &shadows{ GetDiagnostics( renderer ).GetShadowDiagnostics() };
            DrawShadowCoverage( shadows );
            DrawShadowWork( shadows );
        } );
    }

    auto DrawShadowTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        auto &tracing{ settings.mRayTracing };
        const auto &standard{ context.mStandard };
        const SettingRange distances{
            .mMinimum = kMinimumShadowDistance,
            .mMaximum = kLongestShadowDistance,
            .mFormat = "%.0f m",
            .mFlags = ImGuiSliderFlags_None,
        };

        if ( context.mMode == RendererMode::eCompatibility ) {
            form.List( "renderer_quality", settings.mQuality.mShadowQuality, standard.mQuality.mShadowQuality, "renderer_shadow_qualities" );
            form.Slider( "renderer_shadow_distance", settings.mShadowDistance, standard.mShadowDistance, distances );
            form.BeginAdvanced();
            DrawShadowNumbers( form, context.mRenderer );
            return;
        }

        form.List( "renderer_shadow_method", settings.mShadowMethod, standard.mShadowMethod, "renderer_shadow_methods", "renderer_shadow_method_help" );
        form.Switch( "renderer_ray_traced_shadows", settings.mQuality.mRayTracedShadows, standard.mQuality.mRayTracedShadows,
            context.GetRayHelp( "renderer_ray_shadow_softness_help" ), context.mHasRays );
        form.List( "renderer_quality", settings.mQuality.mShadowQuality, standard.mQuality.mShadowQuality, "renderer_shadow_qualities", "renderer_shadow_quality_help" );
        form.Slider( "renderer_shadow_distance", settings.mShadowDistance, standard.mShadowDistance, distances );
        form.Switch( "renderer_contact_shadows", settings.mContactShadowsEnabled, standard.mContactShadowsEnabled, "renderer_contact_shadows_help" );

        form.BeginAdvanced();
        form.Switch( "renderer_cascaded_shadows", settings.mQuality.mCascadedShadowsEnabled, standard.mQuality.mCascadedShadowsEnabled, "renderer_cascaded_shadows_help" );

        {
            const SettingsForm::Enabled contact{ form, settings.mContactShadowsEnabled };
            form.Slider( "renderer_contact_shadow_length", settings.mContactShadowLength, standard.mContactShadowLength,
                { .mMinimum = kShortestContactShadow, .mMaximum = kMaximumContactShadow, .mFormat = "%.2f m" }, "renderer_contact_shadow_length_help" );
        }

        {
            const SettingsForm::Enabled traced{ form, context.mHasRays && settings.mQuality.mRayTracedShadows };
            const bool canSample{ RenderSystem::Get()->GetGpuDevice()->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayQueries ) };
            form.Switch( "renderer_sampled_lamps", tracing.mSampledLampsEnabled, standard.mRayTracing.mSampledLampsEnabled, "renderer_sampled_lamps_help", canSample );

            const SettingsForm::Enabled each{ form, !tracing.mSampledLampsEnabled };
            form.Count( "renderer_samples_per_pixel", tracing.mShadowSamplesPerFrame, standard.mRayTracing.mShadowSamplesPerFrame,
                { .mMinimum = 1, .mMaximum = RayTracingConfiguration::kMaxShadowSamplesPerFrame } );
        }

        form.Switch( "renderer_visualize_cascades", settings.mVisualizeCascades, standard.mVisualizeCascades, "renderer_scene_tint_red_green_blue_yellow_from_near_to_far" );
        DrawShadowNumbers( form, context.mRenderer );
    }

    // =================================================
    // Bounced light

    auto GetBouncedLightState( const RendererTopicContext &context ) -> eastl::string {
        switch ( context.mSettings.mRayTracing.mIndirectLighting ) {
            case IndirectLighting::eProbeVolumes:
                return MKT_LOC( "renderer_state_probes" );
            case IndirectLighting::eRayTraced:
                return MKT_LOC( "renderer_state_rays" );
            default:
                return MKT_LOC( "renderer_state_sky" );
        }
    }

    // What to look at to judge bounced light.
    static auto DrawBouncedLightView( SettingsForm &form, SceneRenderSettings &settings ) -> void {
        constexpr eastl::array kViews{ FinalImageType::eTonemap_Output, FinalImageType::eAmbientLight, FinalImageType::eRadianceCache, FinalImageType::eRadianceCacheState };
        const bool isTraced{ settings.mRayTracing.mIndirectLighting == IndirectLighting::eRayTraced };
        const eastl::array<SettingOption, kViews.size()> options{
            SettingOption{ .mKey = "editor_layer_default" },
            SettingOption{ .mKey = "renderer_output_ambient_light", .mHelpKey = "renderer_output_ambient_light_help",
                .mIsAvailable = settings.mRayTracing.mIndirectLighting != IndirectLighting::eEnvironment },
            SettingOption{ .mKey = "renderer_output_radiance_cache", .mHelpKey = "renderer_output_radiance_cache_help", .mIsAvailable = isTraced },
            SettingOption{ .mKey = "renderer_output_radiance_cache_state", .mHelpKey = "renderer_output_radiance_cache_state_help", .mIsAvailable = isTraced },
        };

        const auto *found{ eastl::find( kViews.begin(), kViews.end(), settings.mView.mFinalImage ) };
        auto view{ found == kViews.end() ? usize{} : static_cast<usize>( found - kViews.begin() ) };

        if ( form.Choice( "renderer_output_view", view, usize{}, options ) ) {
            settings.mView.mFinalImage = kViews[view];
        }
    }

    auto DrawBouncedLightTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &tracing{ context.mSettings.mRayTracing };
        const auto &standard{ context.mStandard.mRayTracing };

        // Baked light works on every device; only the live kind needs rays.
        const eastl::array<SettingOption, 3> methods{
            SettingOption{ .mKey = "renderer_indirect_method_sky", .mHelpKey = "renderer_indirect_method_sky_help" },
            SettingOption{ .mKey = "renderer_indirect_method_probes", .mHelpKey = "renderer_indirect_method_probes_help" },
            SettingOption{ .mKey = "renderer_indirect_method_rays", .mHelpKey = context.GetRayHelp( "renderer_indirect_method_rays_help" ), .mIsAvailable = context.mHasRays },
        };

        form.Choice( "renderer_indirect_method", tracing.mIndirectLighting, standard.mIndirectLighting, methods );

        {
            const SettingsForm::Enabled traced{ form, tracing.mIndirectLighting == IndirectLighting::eRayTraced };
            form.Choice( "renderer_indirect_quality", context.mSettings.mQuality.mIndirectQuality, context.mStandard.mQuality.mIndirectQuality, kIndirectQualities );
        }

        DrawBouncedLightView( form, context.mSettings );
        form.BeginAdvanced();

        // Fast traces nothing for the pixels themselves.
        const SettingsForm::Enabled traced{ form, GetRayTracingSetup( context.mSettings ).TracesIndirectLight() };
        form.Count( "renderer_indirect_samples_per_frame", tracing.mRayGiSamplesPerFrame, standard.mRayGiSamplesPerFrame, kIndirectSamples, "renderer_shared_indirect_sampling_help" );
        form.Count( "renderer_gi_indirect_bounces", tracing.mRayGiMaxBounces, standard.mRayGiMaxBounces, kIndirectBounces );
    }

    // =================================================
    // Reflections

    enum class ReflectionMethod : u8 {
        eProbes,
        eScreen,
        eRays,
    };

    MKT_NODISCARD static auto GetReflectionMethod( const SceneRenderSettings &settings ) -> ReflectionMethod {
        return settings.mRayTracing.mReflectionsEnabled ? ReflectionMethod::eRays :
               settings.mScreenSpaceReflections.mEnabled ? ReflectionMethod::eScreen : ReflectionMethod::eProbes;
    }

    auto GetReflectionState( const RendererTopicContext &context ) -> eastl::string {
        constexpr eastl::array kKeys{ "renderer_state_probes", "renderer_state_screen", "renderer_state_rays" };
        return MKT_LOC( kKeys[static_cast<usize>( GetReflectionMethod( context.mSettings ) )] );
    }

    static auto DrawScreenSpaceReflections( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &reflections{ context.mSettings.mScreenSpaceReflections };
        const auto &standard{ context.mStandard.mScreenSpaceReflections };

        form.Switch( "renderer_ssr_half_resolution", reflections.mHalfResolution, standard.mHalfResolution );
        form.Slider( "renderer_ssr_max_distance", reflections.mMaxDistance, standard.mMaxDistance, { .mMinimum = 0.1f, .mMaximum = 200.0f, .mFormat = "%.1f m", .mFlags = ImGuiSliderFlags_None } );
        form.Slider( "renderer_intensity", reflections.mIntensity, standard.mIntensity, {} );
        form.Note( MKT_LOC( "renderer_ssr_help" ) );

        form.BeginAdvanced();
        form.Count( "renderer_ssr_max_steps", reflections.mMaxSteps, standard.mMaxSteps, { .mMinimum = 16, .mMaximum = 256 } );
        form.Count( "renderer_ssr_spatial_samples", reflections.mSpatialSamples, standard.mSpatialSamples, { .mMinimum = 1, .mMaximum = 16 } );
        form.Slider( "renderer_ssr_thickness", reflections.mThickness, standard.mThickness, { .mMinimum = 0.005f, .mMaximum = 1.0f, .mFormat = "%.3f m" } );
        form.Slider( "renderer_ssr_max_roughness", reflections.mMaxRoughness, standard.mMaxRoughness, { .mMinimum = 0.05f } );
        form.Slider( "renderer_ssr_history_weight", reflections.mHistoryWeight, standard.mHistoryWeight, { .mMaximum = 0.98f } );
        form.Slider( "renderer_ssr_sampling_bias", reflections.mSamplingBias, standard.mSamplingBias, { .mMaximum = 0.9f } );
    }

    static auto DrawTracedReflections( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &tracing{ context.mSettings.mRayTracing };
        const auto &standard{ context.mStandard.mRayTracing };

        form.Choice( "renderer_indirect_quality", context.mSettings.mQuality.mIndirectQuality, context.mStandard.mQuality.mIndirectQuality, kIndirectQualities );
        form.BeginAdvanced();
        form.Count( "renderer_indirect_samples_per_frame", tracing.mRayGiSamplesPerFrame, standard.mRayGiSamplesPerFrame, kIndirectSamples, "renderer_shared_indirect_sampling_help" );
        form.Count( "renderer_maximum_bounces", tracing.mReflectionMaxBounces, standard.mReflectionMaxBounces, kIndirectBounces );
    }

    auto DrawReflectionTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        const eastl::array<SettingOption, 3> methods{
            SettingOption{ .mKey = "renderer_reflection_method_probes", .mHelpKey = "renderer_reflection_method_probes_help" },
            SettingOption{ .mKey = "renderer_reflection_method_screen", .mHelpKey = "renderer_reflection_method_screen_help" },
            SettingOption{ .mKey = "renderer_reflection_method_rays", .mHelpKey = context.GetRayHelp( "renderer_reflection_method_rays_help" ), .mIsAvailable = context.mHasRays },
        };
        auto method{ GetReflectionMethod( settings ) };

        if ( form.Choice( "renderer_indirect_method", method, GetReflectionMethod( context.mStandard ), methods ) ) {
            settings.mRayTracing.mReflectionsEnabled = method == ReflectionMethod::eRays;

            // Behind rays the other choice stays, for coming back.
            if ( method != ReflectionMethod::eRays ) {
                settings.mScreenSpaceReflections.mEnabled = method == ReflectionMethod::eScreen;
            }
        }

        if ( method == ReflectionMethod::eScreen ) {
            DrawScreenSpaceReflections( form, context );
        } else if ( method == ReflectionMethod::eRays ) {
            DrawTracedReflections( form, context );
        }
    }

    // =================================================
    // Occlusion

    enum class OcclusionMethod : u8 {
        eOff,
        eSsao,
        eGtao,
        eCortao,
        eRays,
    };

    static constexpr eastl::array kScreenOcclusionMethods{
        AmbientOcclusionMethod::eNone,
        AmbientOcclusionMethod::eSsao,
        AmbientOcclusionMethod::eGtao,
        AmbientOcclusionMethod::eCortao,
    };

    MKT_NODISCARD static auto GetOcclusionMethod( const SceneRenderSettings &settings ) -> OcclusionMethod {
        if ( settings.mRayTracing.mAmbientOcclusionEnabled ) {
            return OcclusionMethod::eRays;
        }

        const auto *found{ eastl::find( kScreenOcclusionMethods.begin(), kScreenOcclusionMethods.end(), settings.mQuality.mAmbientOcclusion ) };
        return static_cast<OcclusionMethod>( found - kScreenOcclusionMethods.begin() );
    }

    auto GetOcclusionState( const RendererTopicContext &context ) -> eastl::string {
        switch ( GetOcclusionMethod( context.mSettings ) ) {
            case OcclusionMethod::eSsao:
                return "SSAO";
            case OcclusionMethod::eGtao:
                return "GTAO";
            case OcclusionMethod::eCortao:
                return "CORTAO";
            case OcclusionMethod::eRays:
                return MKT_LOC( "renderer_state_rays" );
            default:
                return MKT_LOC( "renderer_state_off" );
        }
    }

    static constexpr SettingRange kOcclusionIntensity{ .mMaximum = kMaxAmbientOcclusionIntensity };

    static auto DrawSsao( SettingsForm &form, SsaoSettings &ssao, const SsaoSettings &standard ) -> void {
        form.Slider( "renderer_intensity", ssao.mIntensity, standard.mIntensity, kOcclusionIntensity );
        form.Slider( "renderer_ssao_radius", ssao.mRadius, standard.mRadius, { .mMinimum = SsaoSettings::kMinRadius, .mMaximum = SsaoSettings::kMaxRadius, .mFormat = "%.3f" } );

        form.BeginAdvanced();
        form.Slider( "renderer_ssao_bias", ssao.mBias, standard.mBias, { .mMaximum = SsaoSettings::kMaxBias, .mFormat = "%.3f" } );
        form.Count( "renderer_ssao_samples", ssao.mSamples, standard.mSamples, { .mMinimum = SsaoSettings::kMinSamples, .mMaximum = SsaoSettings::kMaxSamples } );
        form.Count( "renderer_ssao_blur_radius", ssao.mBlurRadius, standard.mBlurRadius, { .mMaximum = SsaoSettings::kMaxBlurRadius } );
        form.Slider( "renderer_ssao_blur_depth", ssao.mBlurDepthSigma, standard.mBlurDepthSigma,
            { .mMinimum = SsaoSettings::kMinBlurDepthSigma, .mMaximum = SsaoSettings::kMaxBlurDepthSigma, .mFormat = "%.3f" } );
    }

    static auto DrawGtao( SettingsForm &form, GtaoSettings &gtao, const GtaoSettings &standard ) -> void {
        form.Slider( "renderer_intensity", gtao.mIntensity, standard.mIntensity, kOcclusionIntensity );
        form.Slider( "renderer_gtao_radius", gtao.mRadius, standard.mRadius, { .mMinimum = 0.01f, .mMaximum = 20.0f, .mFormat = "%.3f" } );

        form.BeginAdvanced();
        form.Slider( "renderer_gtao_falloff", gtao.mFalloffRange, standard.mFalloffRange, { .mMinimum = 0.05f, .mMaximum = 1.0f, .mFormat = "%.3f" } );
        form.Slider( "renderer_gtao_power", gtao.mFinalValuePower, standard.mFinalValuePower, { .mMinimum = 0.5f, .mMaximum = 4.0f } );
        form.Count( "renderer_gtao_slices", gtao.mSlices, standard.mSlices, { .mMinimum = 1, .mMaximum = GtaoSettings::kMaxSlices } );
        form.Count( "renderer_gtao_steps", gtao.mStepsPerSlice, standard.mStepsPerSlice, { .mMinimum = 1, .mMaximum = GtaoSettings::kMaxStepsPerSlice } );
        form.CountOnRelease( "renderer_gtao_denoise_passes", gtao.mDenoisePasses, standard.mDenoisePasses, { .mMaximum = GtaoSettings::kMaxDenoisePasses } );
        form.Slider( "renderer_gtao_denoise_strength", gtao.mDenoiseStrength, standard.mDenoiseStrength, {} );
        form.Slider( "renderer_gtao_radius_multiplier", gtao.mRadiusMultiplier, standard.mRadiusMultiplier, { .mMinimum = 0.5f, .mMaximum = 3.0f, .mFormat = "%.3f" } );
        form.Slider( "renderer_gtao_distribution", gtao.mSampleDistributionPower, standard.mSampleDistributionPower, { .mMinimum = 1.0f, .mMaximum = 3.0f, .mFormat = "%.3f" } );
        form.Slider( "renderer_gtao_thin_occluders", gtao.mThinOccluderCompensation, standard.mThinOccluderCompensation, { .mFormat = "%.3f" } );
        form.Slider( "renderer_gtao_mip_offset", gtao.mDepthMipOffset, standard.mDepthMipOffset, { .mMaximum = 6.0f, .mFormat = "%.3f" } );
    }

    static auto DrawCortao( SettingsForm &form, CortaoSettings &cortao, const CortaoSettings &standard ) -> void {
        form.Slider( "renderer_intensity", cortao.mIntensity, standard.mIntensity, kOcclusionIntensity );
        form.Slider( "renderer_cortao_screen_radius", cortao.mMaxScreenRadius, standard.mMaxScreenRadius,
            { .mMinimum = CortaoSettings::kMinScreenRadius, .mMaximum = CortaoSettings::kMaxScreenRadius, .mFormat = "%.3f" } );

        form.BeginAdvanced();
        form.Slider( "renderer_cortao_mip_bias", cortao.mMipBias, standard.mMipBias, { .mMinimum = CortaoSettings::kMinMipBias, .mMaximum = CortaoSettings::kMaxMipBias } );
        form.Slider( "renderer_cortao_slope_compensation", cortao.mMaxSlopeCompensation, standard.mMaxSlopeCompensation,
            { .mMinimum = CortaoSettings::kMinSlopeCompensation, .mMaximum = CortaoSettings::kMaxSlopeCompensation } );
        form.Slider( "renderer_cortao_backface_threshold", cortao.mBackfaceThreshold, standard.mBackfaceThreshold,
            { .mMinimum = CortaoSettings::kMinBackfaceThreshold, .mMaximum = CortaoSettings::kMaxBackfaceThreshold } );
        form.Slider( "renderer_cortao_backface_boost", cortao.mBackfaceBoost, standard.mBackfaceBoost, { .mMaximum = CortaoSettings::kMaxBackfaceBoost } );
        form.Slider( "renderer_cortao_depth_sensitivity", cortao.mFilterDepthSensitivity, standard.mFilterDepthSensitivity,
            { .mMinimum = CortaoSettings::kMinFilterDepthSensitivity, .mMaximum = CortaoSettings::kMaxFilterDepthSensitivity, .mFormat = "%.0f" } );
        form.Slider( "renderer_cortao_normal_sensitivity", cortao.mFilterNormalSensitivity, standard.mFilterNormalSensitivity,
            { .mMinimum = CortaoSettings::kMinFilterNormalSensitivity, .mMaximum = CortaoSettings::kMaxFilterNormalSensitivity, .mFormat = "%.1f" } );
    }

    static auto DrawTracedOcclusion( SettingsForm &form, SceneRenderSettings &settings, const RayTracingConfiguration &standard ) -> void {
        auto &tracing{ settings.mRayTracing };
        form.Count( "renderer_ao_samples", tracing.mAoSamplesPerFrame, standard.mAoSamplesPerFrame, { .mMinimum = 1, .mMaximum = 64 } );
        form.Slider( "renderer_ao_distance", tracing.mAoMaxDistance, standard.mAoMaxDistance,
            { .mMaximum = kLongestOcclusionRay, .mFormat = "%.2f m", .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic }, "renderer_ao_help" );

        form.BeginAdvanced();
        form.Switch( "renderer_ao_cosine", tracing.mUseCosineWeightedAoSampling, standard.mUseCosineWeightedAoSampling );

        bool isViewed{ settings.mView.mFinalImage == FinalImageType::eRayTracedAmbientOcclusion };

        if ( form.Switch( "renderer_ao_debug", isViewed, false ) ) {
            settings.mView.mFinalImage = isViewed ? FinalImageType::eRayTracedAmbientOcclusion : FinalImageType::eTonemap_Output;
        }
    }

    auto DrawOcclusionTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        auto &occlusion{ settings.mAmbientOcclusion };
        const auto &standard{ context.mStandard };
        const eastl::array<SettingOption, 5> methods{
            SettingOption{ .mKey = "renderer_occlusion_off" },
            SettingOption{ .mKey = "renderer_ssao", .mHelpKey = "renderer_ssao_help" },
            SettingOption{ .mKey = "renderer_gtao", .mHelpKey = "renderer_gtao_help" },
            SettingOption{ .mKey = "renderer_cortao", .mHelpKey = "renderer_cortao_help" },
            SettingOption{ .mKey = "renderer_reflection_method_rays", .mHelpKey = context.GetRayHelp( "renderer_occlusion_rays_help" ), .mIsAvailable = context.mHasRays },
        };
        auto method{ GetOcclusionMethod( settings ) };

        if ( form.Choice( "renderer_indirect_method", method, GetOcclusionMethod( standard ), methods ) ) {
            settings.mRayTracing.mAmbientOcclusionEnabled = method == OcclusionMethod::eRays;

            // Behind rays the other choice stays, for coming back.
            if ( method != OcclusionMethod::eRays ) {
                settings.mQuality.mAmbientOcclusion = kScreenOcclusionMethods[static_cast<usize>( method )];
            }
        }

        switch ( method ) {
            case OcclusionMethod::eSsao:
                DrawSsao( form, occlusion.mSsao, standard.mAmbientOcclusion.mSsao );
                break;
            case OcclusionMethod::eGtao:
                DrawGtao( form, occlusion.mGtao, standard.mAmbientOcclusion.mGtao );
                break;
            case OcclusionMethod::eCortao:
                DrawCortao( form, occlusion.mCortao, standard.mAmbientOcclusion.mCortao );
                break;
            case OcclusionMethod::eRays:
                DrawTracedOcclusion( form, settings, standard.mRayTracing );
                break;
            default:
                break;
        }
    }

    // =================================================
    // Transparency

    // Order-independent transparency runs in single-sampled raster views; MSAA keeps sorted transparency.
    auto DrawTransparencyTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        auto &transparency{ settings.mTransparency };
        const auto &standard{ context.mStandard.mTransparency };

        form.List( "renderer_transparency_method", transparency.mMethod, standard.mMethod, "renderer_transparency_methods", "renderer_transparency_method_help" );
        const bool isOrderIndependent{ transparency.mMethod == TransparencyMethod::eOrderIndependent };
        const SettingsForm::Enabled independent{ form, isOrderIndependent };

        form.Switch( "renderer_transparency_colored", transparency.mColored, standard.mColored, "renderer_transparency_colored_help" );
        form.Slider( "renderer_transparency_max_distance", transparency.mMaxDistance, standard.mMaxDistance,
            { .mMinimum = 1.0f, .mMaximum = 2000.0f, .mFormat = "%.0f m", .mFlags = ImGuiSliderFlags_None } );

        if ( isOrderIndependent ) {
            const TransparencyLayout layout{
                .mOrderIndependent = true,
                .mCellSize = transparency.mCellSize,
                .mSlices = transparency.mSlices,
                .mColored = transparency.mColored,
            };
            const auto megabytes{ as<f32>( GetTransparencyGridBytes( settings.mQuality.mResolution, layout ) ) / kMegabyte };
            form.Note( string::Format( fmt::runtime( MKT_LOC( "renderer_transparency_memory" ).c_str() ), megabytes ) );

            if ( settings.mQuality.mAntiAliasing == AntiAliasing::eMsaa ) {
                form.Warning( MKT_LOC( "renderer_transparency_msaa" ) );
            }
        }

        // Cell size and slices change the graph.
        form.BeginAdvanced();
        form.CountOnRelease( "renderer_transparency_cell_size", transparency.mCellSize, standard.mCellSize,
            { .mMinimum = kTransparencyMinimumCellSize, .mMaximum = kTransparencyMaximumCellSize, .mFormat = "%.0f px" }, "renderer_transparency_cell_size_help" );
        form.CountOnRelease( "renderer_transparency_slices", transparency.mSlices, standard.mSlices,
            { .mMinimum = kTransparencyMinimumSlices, .mMaximum = kTransparencyMaximumSlices }, "renderer_transparency_slices_help" );
        form.List( "renderer_transparency_debug_view", transparency.mDebugView, standard.mDebugView, "renderer_transparency_debug_views" );
    }

}// namespace mikoto::editor
