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


#include <EASTL/array.h>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorState.hh>
#include <Application/MaterialProperties.hh>
#include <Application/RendererTopics.hh>
#include <Application/SceneUndo.hh>

#include <Renderer/Clouds/Clouds.hh>

#include <Scene/World.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    // Reference white from dim SDR to bright, peaks from entry HDR to mastering.
    static constexpr SettingRange kPaperWhite{ .mMinimum = 80.0f, .mMaximum = 500.0f, .mFormat = "%.0f nits" };
    static constexpr SettingRange kPeak{ .mMinimum = 400.0f, .mMaximum = 4000.0f, .mFormat = "%.0f nits" };

    // Each step of these lists doubles the number before it.
    static constexpr u32 kSmallestCloudField{ 64 };
    static constexpr u32 kSmallestCloudShadowMap{ 256 };

    // renderer::ToneMapper order.
    static constexpr eastl::array<SettingOption, static_cast<usize>( ToneMapper::eCount )> kToneMappers{
        SettingOption{ .mKey = "renderer_aces_fitted", .mHelpKey = "renderer_filmic_contrast_with_compressed_highlights" },
        SettingOption{ .mKey = "renderer_linear_clamp", .mHelpKey = "renderer_applies_exposure_and_clamps_highlights_useful_for_comparison" },
        SettingOption{ .mKey = "renderer_tone_reinhard", .mHelpKey = "renderer_smoothly_compresses_each_color_channel_as_brightness_increases" },
        SettingOption{ .mKey = "renderer_tone_uncharted", .mHelpKey = "renderer_filmic_curve_normalized_against_a_reference_white_point" },
        SettingOption{ .mKey = "renderer_tone_khronos", .mHelpKey = "renderer_preserves_color_through_the_midtones_and_compresses_bright_highlights" },
        SettingOption{ .mKey = "renderer_tone_agx", .mHelpKey = "renderer_agx_description" },
        SettingOption{ .mKey = "renderer_tone_gran_turismo", .mHelpKey = "renderer_gran_turismo_description" },
    };

    // =================================================
    // Fog and clouds

    // A size that doubles from entry to entry.
    static auto DrawDoublingSize( SettingsForm &form, const cstr key, u32 &value, const u32 standard, const u32 smallest, const cstr options ) -> void {
        form.Row( key, value == standard, nullptr,
            [&] {
                int step{};

                while ( ( smallest << step ) < value ) {
                    ++step;
                }

                const bool isEdited{ ImGui::Combo( "##Value", &step, options ) };

                if ( isEdited ) {
                    value = smallest << step;
                }

                return isEdited;
            },
            [&] { value = standard; } );
    }

    static auto DrawCloudShape( SettingsForm &form, CloudsSettings &clouds, const CloudsSettings &standard ) -> void {
        form.Heading( "renderer_heading_cloud_shape" );
        form.Slider( "renderer_clouds_edge_sharpness", clouds.mEdgeSharpness, standard.mEdgeSharpness, {} );
        form.Slider( "renderer_clouds_detail", clouds.mDetailStrength, standard.mDetailStrength, { .mMaximum = 2.0f } );
        form.Slider( "renderer_clouds_near_detail", clouds.mNearDetailFootprint, standard.mNearDetailFootprint, { .mMinimum = 0.01f, .mMaximum = 1.0f, .mFormat = "%.2f m" } );
        form.Slider( "renderer_clouds_detail_mip_bias", clouds.mDetailMipBias, standard.mDetailMipBias, { .mMinimum = -2.0f, .mMaximum = 2.0f } );
        form.Slider( "renderer_clouds_base_flatness", clouds.mBaseFlatness, standard.mBaseFlatness, {} );
    }

    static auto DrawCloudLight( SettingsForm &form, CloudsSettings &clouds, const CloudsSettings &standard ) -> void {
        form.Heading( "renderer_heading_cloud_light" );
        form.Slider( "renderer_clouds_scattering", clouds.mMultipleScattering, standard.mMultipleScattering, { .mMaximum = 0.9f } );
        form.Slider( "renderer_clouds_ambient", clouds.mAmbientIntensity, standard.mAmbientIntensity, { .mMaximum = 4.0f } );
        form.Slider( "renderer_clouds_base_darkness", clouds.mBaseDarkness, standard.mBaseDarkness, {} );
        form.Slider( "renderer_clouds_edge_darkening", clouds.mEdgeDarkening, standard.mEdgeDarkening, {} );
        form.Slider( "renderer_clouds_inner_glow", clouds.mInnerGlow, standard.mInnerGlow, {} );
        DrawDoublingSize( form, "renderer_clouds_shadow_resolution", clouds.mShadowMapResolution, standard.mShadowMapResolution, kSmallestCloudShadowMap,
            "256\0" "512\0" "1024\0" "2048\0" );
        form.Slider( "renderer_clouds_shadow_range", clouds.mShadowMapRange, standard.mShadowMapRange,
            { .mMinimum = 250.0f, .mMaximum = 20000.0f, .mFormat = "%.0f m", .mFlags = ImGuiSliderFlags_None } );
    }

    static auto DrawCloudMarch( SettingsForm &form, CloudsSettings &clouds, const CloudsSettings &standard ) -> void {
        form.Heading( "renderer_heading_cloud_march" );
        form.Count( "renderer_clouds_view_steps", clouds.mMaxSteps, standard.mMaxSteps, { .mMinimum = 32, .mMaximum = 512 } );
        form.Count( "renderer_clouds_light_steps", clouds.mSunSteps, standard.mSunSteps, { .mMinimum = 4, .mMaximum = 64 } );
        form.Slider( "renderer_clouds_step_length", clouds.mStepLength, standard.mStepLength, { .mMinimum = 0.5f, .mMaximum = 128.0f, .mFormat = "%.1f m" } );
        form.Slider( "renderer_clouds_split_distance", clouds.mSplitDistance, standard.mSplitDistance, { .mMaximum = 50000.0f, .mFormat = "%.0f m" } );
        form.Slider( "renderer_clouds_history", clouds.mHistoryWeight, standard.mHistoryWeight, { .mMaximum = 0.98f } );
        form.Slider( "renderer_clouds_animated_jitter", clouds.mAnimatedJitterDistance, standard.mAnimatedJitterDistance, { .mMaximum = 2000.0f, .mFormat = "%.0f m" } );
        DrawDoublingSize( form, "renderer_clouds_field_resolution", clouds.mFieldResolution, standard.mFieldResolution, kSmallestCloudField,
            "64 x 32 x 64\0" "128 x 64 x 128\0" "256 x 128 x 256\0" );
        form.Switch( "renderer_clouds_distance_field", clouds.mDistanceFieldEnabled, standard.mDistanceFieldEnabled );
    }

    // Each switches one improvement back to the earlier behavior, to compare them.
    static auto DrawCloudModels( SettingsForm &form, CloudsSettings &clouds, const CloudsSettings &standard ) -> void {
        form.Heading( "renderer_heading_cloud_models" );
        form.List( "renderer_clouds_phase_model", clouds.mPhaseModel, standard.mPhaseModel, "renderer_clouds_phase_model_options" );
        form.List( "renderer_clouds_ambient_model", clouds.mAmbientModel, standard.mAmbientModel, "renderer_clouds_ambient_model_options" );
        form.List( "renderer_clouds_aerial_model", clouds.mAerialModel, standard.mAerialModel, "renderer_clouds_aerial_model_options" );
        form.List( "renderer_clouds_jitter_model", clouds.mJitterModel, standard.mJitterModel, "renderer_clouds_jitter_model_options" );
        form.List( "renderer_clouds_debug", clouds.mDebugView, standard.mDebugView, "renderer_clouds_debug_options" );
    }

    auto DrawAirTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        auto &clouds{ settings.mClouds };
        const auto &standard{ context.mStandard };

        form.Heading( "renderer_fog_title" );
        form.List( "renderer_quality", settings.mFogQuality, standard.mFogQuality, "renderer_fog_qualities", "renderer_fog_quality_tooltip" );
        form.Heading( "renderer_clouds_title" );

        // Path tracing follows light through the volumes themselves.
        if ( context.mMode == RendererMode::ePathTraced ) {
            form.Note( MKT_LOC( "renderer_clouds_path_help" ) );
            return;
        }

        form.Switch( "renderer_enabled", clouds.mEnabled, standard.mClouds.mEnabled, "renderer_clouds_help" );
        const SettingsForm::Enabled shown{ form, clouds.mEnabled };
        form.List( "renderer_clouds_trace_resolution", clouds.mTraceResolution, standard.mClouds.mTraceResolution, "renderer_clouds_trace_resolution_options" );

        if ( clouds.mTraceResolution == CloudTraceResolution::eNearQuarter ) {
            form.Slider( "renderer_clouds_layer_distance", clouds.mLayerDistance, standard.mClouds.mLayerDistance, { .mMinimum = 50.0f, .mMaximum = 5000.0f, .mFormat = "%.0f m" } );
        }

        form.Slider( "renderer_clouds_max_distance", clouds.mMaxDistance, standard.mClouds.mMaxDistance,
            { .mMinimum = 100.0f, .mMaximum = 200000.0f, .mFormat = "%.0f m", .mFlags = ImGuiSliderFlags_None } );
        form.Switch( "renderer_clouds_shadows", clouds.mCastSurfaceShadows, standard.mClouds.mCastSurfaceShadows );

        form.BeginAdvanced();
        DrawCloudShape( form, clouds, standard.mClouds );
        DrawCloudLight( form, clouds, standard.mClouds );
        DrawCloudMarch( form, clouds, standard.mClouds );
        DrawCloudModels( form, clouds, standard.mClouds );
    }

    // =================================================
    // Camera effects

    static auto DrawDepthOfField( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        const auto &standard{ context.mStandard };

        form.Heading( "renderer_cinematic_depth_of_field" );

        if ( context.mMode == RendererMode::ePathTraced ) {
            form.Note( MKT_LOC( "renderer_available_in_raster_rendering" ) );
            return;
        }

        form.List( "renderer_quality", settings.mDepthOfFieldQuality, standard.mDepthOfFieldQuality, "renderer_off_low_medium_high_cinematic",
            "renderer_controls_aperture_sampling_higher_settings_improve_bokeh_at_a_greater" );

        {
            const SettingsForm::Enabled focused{ form, settings.mDepthOfFieldQuality != DepthOfFieldQuality::eOff };

            if ( form.Switch( "renderer_visualize_focus_layers", settings.mVisualizeDepthOfField, standard.mVisualizeDepthOfField,
                     "renderer_shows_the_camera_s_circle_of_confusion_before_blur_brightness" ) &&
                 settings.mVisualizeDepthOfField ) {
                settings.mView.mFinalImage = FinalImageType::eTonemap_Output;
            }
        }

        if ( settings.mVisualizeDepthOfField ) {
            form.Block( [] {
                ImGui::TextColored( ImVec4{ 0.2f, 1.0f, 0.2f, 1.0f }, "%s", MKT_LOC( "renderer_green_foreground" ).c_str() );
                ImGui::TextColored( ImVec4{ 0.3f, 0.5f, 1.0f, 1.0f }, "%s", MKT_LOC( "renderer_blue_background" ).c_str() );
                ImGui::TextUnformatted( MKT_LOC( "renderer_black_in_focus" ).c_str() );
            } );
        }

        form.Note( MKT_LOC( "renderer_enable_dof_and_edit_the_lens_in_the_camera_inspector" ) );
    }

    auto DrawCameraTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        const auto &standard{ context.mStandard };

        form.Heading( "renderer_bloom" );
        DrawBloomRows( form, settings.mBloom, standard.mBloom );

        if ( settings.mBloom.mMethod == BloomMethod::eGlow ) {
            form.Note( MKT_LOC( "renderer_bloom_uses_emissive_materials_with_enable_bloom_checked_intensity_sets" ) );
        }

        form.Heading( "renderer_motion_blur" );
        form.Switch( "renderer_motion_blur_enabled", settings.mMotionBlur.mEnabled, standard.mMotionBlur.mEnabled, "renderer_motion_blur_help" );

        {
            const SettingsForm::Enabled blurred{ form, settings.mMotionBlur.mEnabled };
            form.Slider( "renderer_motion_blur_shutter", settings.mMotionBlur.mShutterAngle, standard.mMotionBlur.mShutterAngle,
                { .mMaximum = kFullShutterAngle, .mFormat = "%.0f\u00b0" }, "renderer_motion_blur_shutter_help" );
        }

        DrawDepthOfField( form, context );
    }

    // =================================================
    // Display

    auto GetDisplayState( const RendererTopicContext &context ) -> eastl::string {
        const auto *scene{ context.mState.mActiveScene };
        return scene ? MKT_LOC( kToneMappers[static_cast<usize>( scene->GetToneMapping() )].mKey ) : eastl::string{};
    }

    auto DrawDisplayTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &state{ context.mState };

        // The scene owns the choice: it survives save, load and the Play snapshot, and every renderer of the scene reads it.
        if ( const auto *scene{ state.mActiveScene } ) {
            auto toneMapper{ scene->GetToneMapping() };

            if ( form.Choice( "renderer_tone_mapper", toneMapper, ToneMapper::eAgX, kToneMappers ) ) {
                EditSceneSettings( state, MKT_LOC( "undo_tone_mapping" ), [toneMapper]( scene::World &world ) {
                    world.SetToneMapping( toneMapper );
                } );
            }

            form.Note( MKT_LOC( "renderer_view_the_default_output_to_compare_operators_saved_with_the" ) );
            form.Note( MKT_LOC( "renderer_exposure_and_gamma_follow_the_active_camera" ) );
        } else {
            form.Note( MKT_LOC( "renderer_open_a_scene_to_configure_tone_mapping" ) );
        }

        // The output belongs to the renderer: it describes the screen.
        auto &display{ context.mSettings.mDisplay };
        const auto &standard{ context.mStandard.mDisplay };
        form.List( "renderer_display_output", display.mEncoding, standard.mEncoding, "renderer_display_outputs", "renderer_display_output_tooltip" );

        const SettingsForm::Enabled bright{ form, display.mEncoding == DisplayEncoding::ePq };
        form.Slider( "renderer_paper_white", display.mPaperWhite, standard.mPaperWhite, kPaperWhite );
        form.Slider( "renderer_peak_brightness", display.mPeak, standard.mPeak, kPeak );
        display.mPeak = glm::max( display.mPeak, display.mPaperWhite );
    }

}// namespace mikoto::editor
