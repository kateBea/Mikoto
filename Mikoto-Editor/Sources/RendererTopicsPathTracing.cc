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


#include <Core/String.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/RendererTools.hh>
#include <Application/RendererTopics.hh>

#include <Renderer/Core/LightUnits.hh>
#include <Renderer/RayTracing/RayTracing.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr f32 kLuminanceDragSpeed{ 100.0f };
    static constexpr f32 kHeightDragSpeed{ 0.01f };
    static constexpr SettingCountRange kPathBounces{ .mMinimum = 1, .mMaximum = 32 };

    MKT_NODISCARD static auto GetShaderStateKey( const PathShaderState state ) -> cstr {
        switch ( state ) {
            case PathShaderState::eBuilding:
                return "renderer_path_shader_building";
            case PathShaderState::eSpecialized:
                return "renderer_path_shader_specialized";
            case PathShaderState::eFailed:
                return "renderer_path_shader_failed";
            default:
                return "renderer_path_shader_general";
        }
    }

    static auto DrawSampling( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &tracing{ context.mSettings.mRayTracing };
        const auto &standard{ context.mStandard.mRayTracing };
        const bool hasMemory{ context.mSettings.mDenoiser.HasMemory() };

        form.List( "renderer_sample_budget", tracing.mPathSampleBudget, standard.mPathSampleBudget, "renderer_sample_budgets", "renderer_sample_budget_tooltip" );

        {
            const SettingsForm::Enabled fixed{ form, tracing.mPathSampleBudget == PathSampleBudget::eFixed };
            form.Count( "renderer_samples_per_pixel", tracing.mPathSamplesPerFrame, standard.mPathSamplesPerFrame,
                { .mMinimum = 1, .mMaximum = RayTracingConfiguration::kMaxPathSamplesPerFrame } );
        }

        form.Count( "renderer_maximum_bounces", tracing.mPathMaxBounces, standard.mPathMaxBounces, kPathBounces );
        form.Switch( "renderer_caustics", tracing.mCausticsEnabled, standard.mCausticsEnabled, "renderer_caustics_tooltip" );

        {
            // A denoiser with a memory never finishes.
            const SettingsForm::Enabled finishing{ form, !hasMemory };
            form.Row( "renderer_sample_limit", tracing.mPathMaxSamples == standard.mPathMaxSamples, nullptr,
                [&] {
                    int limit{ as<int>( tracing.mPathMaxSamples ) };
                    const bool isEdited{ ImGui::InputInt( "##Value", &limit ) };
                    tracing.mPathMaxSamples = as<u32>( glm::max( limit, 1 ) );
                    return isEdited;
                },
                [&] { tracing.mPathMaxSamples = standard.mPathMaxSamples; } );
        }

        form.Metric( "renderer_accumulated_samples_label", string::Format( "{}", GetDiagnostics( context.mRenderer ).GetPathSampleCount() ) );

        if ( form.Action( "renderer_accumulation", "renderer_restart_accumulation" ) ) {
            context.mRenderer.ResetPathAccumulation();
        }
    }

    static auto DrawLessNoise( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &tracing{ context.mSettings.mRayTracing };
        const auto &standard{ context.mStandard.mRayTracing };

        form.Heading( "renderer_heading_less_noise" );
        form.Switch( "renderer_restir", tracing.mRestirDirectEnabled, standard.mRestirDirectEnabled, "renderer_restir_tooltip" );
        form.List( "renderer_restir_indirect", tracing.mRestirIndirectMode, standard.mRestirIndirectMode, "renderer_restir_indirect_modes", "renderer_restir_indirect_tooltip" );
        form.Switch( "renderer_radiance_cache", tracing.mRadianceCacheEnabled, standard.mRadianceCacheEnabled, "renderer_radiance_cache_tooltip" );
        form.Switch( "renderer_path_guiding", tracing.mPathGuidingEnabled, standard.mPathGuidingEnabled, "renderer_path_guiding_tooltip" );
        form.Switch( "renderer_adaptive_sampling", tracing.mAdaptiveSamplingEnabled, standard.mAdaptiveSamplingEnabled, "renderer_adaptive_sampling_tooltip" );

        {
            const SettingsForm::Enabled adaptive{ form, tracing.mAdaptiveSamplingEnabled };
            form.Slider( "renderer_adaptive_threshold", tracing.mAdaptiveSamplingThreshold, standard.mAdaptiveSamplingThreshold, {
                .mMinimum = kMinAdaptiveSamplingThreshold,
                .mMaximum = kMaxAdaptiveSamplingThreshold,
                .mFormat = "%.3f",
                .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic,
            } );
        }

        form.List( "renderer_firefly_clamp", tracing.mFireflyClamp, standard.mFireflyClamp, "renderer_firefly_clamps", "renderer_firefly_clamp_tooltip" );

        {
            const SettingsForm::Enabled own{ form, tracing.mFireflyClamp == PathFireflyClamp::eUser };
            form.Row( "renderer_firefly_clamp_nits", tracing.mFireflyClampNits == standard.mFireflyClampNits, nullptr,
                [&] {
                    return ImGui::DragFloat( "##Value", &tracing.mFireflyClampNits, kLuminanceDragSpeed, kMinFireflyClampNits, kMaxLuminance, "%.0f nits",
                        ImGuiSliderFlags_Logarithmic );
                },
                [&] { tracing.mFireflyClampNits = standard.mFireflyClampNits; } );
        }

        {
            const SettingsForm::Enabled remembered{ form, context.mSettings.mDenoiser.HasMemory() };
            form.List( "renderer_path_density", tracing.mPathDensity, standard.mPathDensity, "renderer_path_densities", "renderer_path_density_tooltip" );
        }
    }

    static auto DrawSpecial( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &tracing{ context.mSettings.mRayTracing };
        const auto &standard{ context.mStandard.mRayTracing };

        form.Heading( "renderer_heading_special" );
        form.Switch( "renderer_spectral_rendering", tracing.mSpectralRenderingEnabled, standard.mSpectralRenderingEnabled );
        form.Switch( "renderer_shadow_catcher", tracing.mShadowCatcherEnabled, standard.mShadowCatcherEnabled, "renderer_shadow_catcher_tooltip" );

        {
            const SettingsForm::Enabled catching{ form, tracing.mShadowCatcherEnabled };
            form.Row( "renderer_shadow_catcher_height", tracing.mShadowCatcherHeight == standard.mShadowCatcherHeight, nullptr,
                [&] { return ImGui::DragFloat( "##Value", &tracing.mShadowCatcherHeight, kHeightDragSpeed, 0.0f, 0.0f, "%.3f m" ); },
                [&] { tracing.mShadowCatcherHeight = standard.mShadowCatcherHeight; } );
        }

        form.Switch( "renderer_openpbr_oracle", tracing.mOpenPbrOracleEnabled, standard.mOpenPbrOracleEnabled, "renderer_openpbr_oracle_tooltip" );
        form.Switch( "renderer_optimize_shader", tracing.mShaderSpecializationEnabled, standard.mShaderSpecializationEnabled );
        form.Metric( "renderer_path_shader", MKT_LOC( GetShaderStateKey( GetDiagnostics( context.mRenderer ).GetPathShaderState() ) ) );
        form.Switch( "renderer_ray_query_compute", tracing.mRayQueryComputeEnabled, standard.mRayQueryComputeEnabled, "renderer_ray_query_compute_tooltip" );
    }

    auto DrawPathTracingTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        DrawSampling( form, context );
        form.BeginAdvanced();
        DrawLessNoise( form, context );
        DrawSpecial( form, context );
    }

}// namespace mikoto::editor
