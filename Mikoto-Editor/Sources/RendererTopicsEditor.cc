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


#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorState.hh>
#include <Application/RenderOutputViews.hh>
#include <Application/RendererTopics.hh>

#include <FrameGraph/RayScenePartitions.hh>

#include <Graphics/Core/FrameDebugger.hh>
#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Modules/Geometry/VirtualGeometryWorld.hh>
#include <Graphics/Modules/Overlays/OutlineSet.hh>
#include <Graphics/Modules/RayTracing/RayTracingModule.hh>

#include <Math/CoordinateSystem.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::graphics;

    static constexpr SettingRange kGridCell{
        .mMinimum = 0.01f,
        .mMaximum = 10000.0f,
        .mFormat = "%.2f m",
        .mFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic,
    };

    // =================================================
    // Viewport

    static auto DrawOutputView( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &view{ context.mSettings.mView.mFinalImage };

        // The choices apply themselves.
        form.Row( "renderer_output_view", view == FinalImageType::eTonemap_Output, nullptr,
            [&] {
                if ( imgui::widget::BeginDropdown( "##Value", GetRenderOutputName( context.mRenderer ).c_str(), ImGuiComboFlags_HeightLargest ) ) {
                    DrawRenderOutputChoices( context.mRenderer, context.mState.mFinalComposition );
                    ImGui::EndCombo();
                }

                return false;
            },
            [&] { view = FinalImageType::eTonemap_Output; } );
    }

    // What the arrows bring back.
    MKT_NODISCARD static auto GetStandardStyle() -> const SceneViewStyle & {
        static const SceneViewStyle standard{};
        return standard;
    }

    static auto DrawGrid( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &grid{ context.mState.mSceneViewStyle.mGrid };
        auto &isVisible{ context.mState.mViewSettings.mShowGrid };
        const auto &standard{ GetStandardStyle().mGrid };

        // The scene view applies it every frame ( EditorLayer::RenderScene ).
        form.Heading( "renderer_infinite_grid" );
        form.Switch( "renderer_grid_shown", isVisible, true );

        const SettingsForm::Enabled shown{ form, isVisible };
        form.Slider( "renderer_grid_cell_size", grid.mCellSize, standard.mCellSize, kGridCell );
        form.Slider( "renderer_grid_opacity", grid.mOpacity, standard.mOpacity, {} );
    }

    static auto DrawGridLines( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &grid{ context.mState.mSceneViewStyle.mGrid };
        const auto &standard{ GetStandardStyle().mGrid };

        form.Heading( "renderer_infinite_grid" );
        const SettingsForm::Enabled shown{ form, context.mState.mViewSettings.mShowGrid };
        form.Slider( "renderer_grid_line_width", grid.mLineWidth, standard.mLineWidth, { .mMinimum = 0.5f, .mMaximum = 4.0f, .mFormat = "%.1f px" } );
        form.Slider( "renderer_grid_axis_width", grid.mAxisWidth, standard.mAxisWidth, { .mMinimum = 0.5f, .mMaximum = 8.0f, .mFormat = "%.1f px" } );
        form.Switch( "renderer_grid_x_axis", grid.mShowXAxis, standard.mShowXAxis );
        form.Switch( "renderer_grid_y_axis", grid.mShowYAxis, standard.mShowYAxis );
        form.Switch( "renderer_grid_z_axis", grid.mShowZAxis, standard.mShowZAxis );
    }

    static auto DrawSelectionOutline( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &outline{ context.mState.mSceneViewStyle.mSelection };
        const auto &standard{ GetStandardStyle().mSelection };

        form.Heading( "renderer_entity_selection_outline" );
        form.Slider( "renderer_width", outline.mWidth, standard.mWidth,
            { .mMinimum = kMinOutlineWidth, .mMaximum = kMaxOutlineWidth, .mFormat = "%.1f px" }, "renderer_applied_to_the_selected_entity_and_its_highlighted_hierarchy" );
        form.Slider( "outline_fade", outline.mFade, standard.mFade, {}, "outline_fade_help" );
        form.Row( "renderer_color", outline.mColor == standard.mColor, nullptr,
            [&] { return ImGui::ColorEdit4( "##Value", &outline.mColor.x, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_DisplayRGB ); },
            [&] { outline.mColor = standard.mColor; } );
    }

    // Numbers over the picture. They belong to the editor's state, not to the renderer.
    static auto DrawOverlays( SettingsForm &form, EditorState &state ) -> void {
        form.Heading( "renderer_heading_overlays" );
        form.Switch( "renderer_statistics_overlay", state.mShowRendererInfo, false );
        form.List( "viewport_gpu_overlay", state.mGpuOverlay, GpuOverlayDetail::eOff, "viewport_gpu_overlay_options", "viewport_gpu_overlay_help" );

        if ( state.mShowRendererInfo ) {
            form.List( "renderer_statistics_corner", state.mRendererInfoCorner, OverlayCorner::eBottomRight, "renderer_statistics_corners" );
        }

        if ( state.mGpuOverlay != GpuOverlayDetail::eOff ) {
            form.List( "renderer_gpu_overlay_corner", state.mGpuOverlayCorner, OverlayCorner::eBottomLeft, "renderer_statistics_corners" );
        }
    }

    // Shown, not editable: the engine has no other system yet.
    static auto DrawCoordinateSystem( SettingsForm &form ) -> void {
        auto system{ math::kEngineCoordinateSystem };
        const SettingsForm::Enabled fixed{ form, false };

        form.Heading( "coordinate_system" );
        form.List( "renderer_axes", system, math::kEngineCoordinateSystem, "coordinate_system_options", "renderer_coordinate_system_fixed" );
        form.Note( MKT_LOC( "renderer_coordinate_system_fixed" ) );
    }

    auto DrawViewportTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        const bool isSimple{ context.mMode == RendererMode::eCompatibility };

        if ( !isSimple ) {
            DrawOutputView( form, context );
            DrawGrid( form, context );
        }

        DrawSelectionOutline( form, context );
        DrawOverlays( form, context.mState );
        form.BeginAdvanced();

        if ( !isSimple ) {
            if ( form.Switch( "renderer_visualize_main_camera_frustum", settings.mVisualizeFrustum, context.mStandard.mVisualizeFrustum,
                     "renderer_scene_view_only_green_intersecting_draw_bounds_red_outside_amber" ) &&
                 settings.mVisualizeFrustum ) {
                settings.mView.mFinalImage = FinalImageType::eTonemap_Output;
            }

            if ( !context.mState.mGameCamera ) {
                form.Note( MKT_LOC( "renderer_set_an_active_camera_as_main_camera_in_the_inspector" ) );
            }

            DrawGridLines( form, context );
        }

        DrawCoordinateSystem( form );
    }

    // =================================================
    // Engine

    // How the scene for rays is built, where the GPU Device has a faster way.
    static auto DrawRayScene( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &tracing{ context.mSettings.mRayTracing };
        const auto &standard{ context.mStandard.mRayTracing };
        const auto &device{ *RenderSystem::Get()->GetGpuDevice() };
        const bool hasClusters{ VirtualRayGeometry::IsSupported() };
        const bool hasPartitions{ RayScenePartitions::IsSupported( device ) };
        const bool hasTubes{ RayTracingModule::CanTraceTubes() };

        form.Heading( "renderer_ray_scene" );
        form.Switch( "renderer_ray_clusters", tracing.mClustersEnabled, standard.mClustersEnabled,
            hasClusters ? "renderer_ray_clusters_help" : "renderer_ray_scene_unsupported", hasClusters );
        form.Switch( "renderer_ray_partitions", tracing.mPartitionsEnabled, standard.mPartitionsEnabled,
            hasPartitions ? "renderer_ray_partitions_help" : "renderer_ray_scene_unsupported", hasPartitions );
        form.Switch( "renderer_ray_tubes", tracing.mHairTubesEnabled, standard.mHairTubesEnabled,
            hasTubes ? "renderer_ray_tubes_help" : "renderer_ray_tubes_unsupported", hasTubes );
    }

    // The frame graph takes these over with every frame.
    static auto DrawFrameGraph( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        const auto &standard{ context.mStandard };

        form.Switch( "renderer_async_compute", settings.mAsyncComputeEnabled, standard.mAsyncComputeEnabled, "renderer_async_compute_help" );
        form.Switch( "renderer_reorder_passes", settings.mPassReorderingEnabled, standard.mPassReorderingEnabled, "renderer_reorder_passes_help" );
        form.Switch( "renderer_group_workloads", settings.mWorkloadBatchingEnabled, standard.mWorkloadBatchingEnabled, "renderer_group_workloads_help" );
        form.Switch( "renderer_merge_read_barriers", settings.mReadBarrierMergingEnabled, standard.mReadBarrierMergingEnabled, "renderer_merge_read_barriers_help" );
        form.Switch( "renderer_group_pass_barriers", settings.mBarrierGroupingEnabled, standard.mBarrierGroupingEnabled, "renderer_group_pass_barriers_help" );
        form.Switch( "renderer_fine_grained_barriers", settings.mFineGrainedBarriersEnabled, standard.mFineGrainedBarriersEnabled, "renderer_fine_grained_barriers_help" );
    }

    static auto DrawCrashTests( SettingsForm &form, bool &isUnlocked ) -> void {
        form.Heading( "stats_crash_tests" );
        form.Note( MKT_LOC( "stats_crash_tests_help" ) );
        form.Switch( "stats_crash_tests_confirm", isUnlocked, false, "stats_crash_tests_help" );

        const SettingsForm::Enabled unlocked{ form, isUnlocked };

        if ( form.Action( "stats_crash_endless_loop", "renderer_crash_now" ) ) {
            RequestCrashTest( CrashTest::eEndlessLoop );
        }

        if ( form.Action( "stats_crash_invalid_address", "renderer_crash_now" ) ) {
            RequestCrashTest( CrashTest::eInvalidAddress );
        }
    }

    auto DrawEngineTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        if ( context.mMode != RendererMode::eCompatibility ) {
            DrawFrameGraph( form, context );

            if ( context.mHasRayPipelines ) {
                DrawRayScene( form, context );
            }
        }

        form.BeginAdvanced();
        DrawCrashTests( form, context.mCrashTestsUnlocked );
    }

}// namespace mikoto::editor
