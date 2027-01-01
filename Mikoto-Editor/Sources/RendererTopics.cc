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

#include <Text/LocalizationService.hh>

#include <Application/EditorState.hh>
#include <Application/ProjectCreationDialog.hh>
#include <Application/RendererTools.hh>
#include <Application/RendererTopics.hh>

#include <Graphics/Core/RenderSystem.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::graphics;

    static constexpr f32 kPercent{ 100.0f };

    static constexpr RendererMode kRaster[]{ RendererMode::eRaster };
    static constexpr RendererMode kPathTraced[]{ RendererMode::ePathTraced };
    static constexpr RendererMode kBoth[]{ RendererMode::eRaster, RendererMode::ePathTraced };
    static constexpr RendererMode kRasterAndSimple[]{ RendererMode::eRaster, RendererMode::eCompatibility };
    static constexpr RendererMode kEverywhere[]{ RendererMode::eRaster, RendererMode::ePathTraced, RendererMode::eCompatibility };

    static constexpr cstr kPictureGroups[]{ "Anti-aliasing", "Output" };
    static constexpr cstr kGeometryGroups[]{ "Geometry" };
    static constexpr cstr kShadowGroups[]{ "Shadows" };
    static constexpr cstr kBouncedLightGroups[]{ "Indirect light", "Ray tracing" };
    static constexpr cstr kReflectionGroups[]{ "Reflections", "Reflection probes" };
    static constexpr cstr kOcclusionGroups[]{ "Ambient occlusion" };
    static constexpr cstr kDenoisingGroups[]{ "Denoising" };
    static constexpr cstr kTransparencyGroups[]{ "Transparency" };
    static constexpr cstr kPathTracingGroups[]{ "Path tracing" };
    static constexpr cstr kAirGroups[]{ "Fog", "Clouds" };
    static constexpr cstr kCameraGroups[]{ "Depth of field", "Motion blur", "Post processing" };
    static constexpr cstr kViewportGroups[]{ "Debug views", "Selection", "Overlays" };

    static constexpr RendererTopic kTopics[]{
        {
            .mName = "renderer_topic_picture",
            .mAbout = "renderer_topic_picture_about",
            .mGroup = RendererTopicGroup::eBasics,
            .mModes = kBoth,
            .mDraw = DrawPictureTopic,
            .mGpuGroups = kPictureGroups,
        },
        {
            .mName = "renderer_topic_geometry",
            .mAbout = "renderer_topic_geometry_about",
            .mGroup = RendererTopicGroup::eBasics,
            .mModes = kRaster,
            .mDraw = DrawGeometryTopic,
            .mGetState = GetGeometryState,
            .mGpuGroups = kGeometryGroups,
        },
        {
            .mName = "renderer_topic_path_tracing",
            .mAbout = "renderer_topic_path_tracing_about",
            .mGroup = RendererTopicGroup::eLight,
            .mModes = kPathTraced,
            .mDraw = DrawPathTracingTopic,
            .mGpuGroups = kPathTracingGroups,
        },
        {
            .mName = "renderer_shadows",
            .mAbout = "renderer_topic_shadows_about",
            .mGroup = RendererTopicGroup::eLight,
            .mModes = kRasterAndSimple,
            .mDraw = DrawShadowTopic,
            .mGetState = GetShadowState,
            .mGpuGroups = kShadowGroups,
        },
        {
            .mName = "renderer_indirect_light",
            .mAbout = "renderer_topic_bounced_light_about",
            .mGroup = RendererTopicGroup::eLight,
            .mModes = kRaster,
            .mDraw = DrawBouncedLightTopic,
            .mGetState = GetBouncedLightState,
            .mGpuGroups = kBouncedLightGroups,
        },
        {
            .mName = "renderer_topic_reflections",
            .mAbout = "renderer_topic_reflections_about",
            .mGroup = RendererTopicGroup::eLight,
            .mModes = kRaster,
            .mDraw = DrawReflectionTopic,
            .mGetState = GetReflectionState,
            .mGpuGroups = kReflectionGroups,
        },
        {
            .mName = "renderer_topic_occlusion",
            .mAbout = "renderer_topic_occlusion_about",
            .mGroup = RendererTopicGroup::eLight,
            .mModes = kRaster,
            .mDraw = DrawOcclusionTopic,
            .mGetState = GetOcclusionState,
            .mGpuGroups = kOcclusionGroups,
        },
        {
            .mName = "renderer_denoising",
            .mAbout = "renderer_topic_denoising_about",
            .mGroup = RendererTopicGroup::eLight,
            .mModes = kBoth,
            .mDraw = DrawDenoisingTopic,
            .mGetState = GetDenoisingState,
            .mGpuGroups = kDenoisingGroups,
        },
        {
            .mName = "renderer_transparency_title",
            .mAbout = "renderer_topic_transparency_about",
            .mGroup = RendererTopicGroup::eLight,
            .mModes = kRaster,
            .mDraw = DrawTransparencyTopic,
            .mGpuGroups = kTransparencyGroups,
        },
        {
            .mName = "renderer_topic_air",
            .mAbout = "renderer_topic_air_about",
            .mGroup = RendererTopicGroup::eEffects,
            .mModes = kBoth,
            .mDraw = DrawAirTopic,
            .mGpuGroups = kAirGroups,
        },
        {
            .mName = "renderer_topic_camera",
            .mAbout = "renderer_topic_camera_about",
            .mGroup = RendererTopicGroup::eEffects,
            .mModes = kBoth,
            .mDraw = DrawCameraTopic,
            .mGpuGroups = kCameraGroups,
        },
        {
            .mName = "renderer_topic_display",
            .mAbout = "renderer_topic_display_about",
            .mGroup = RendererTopicGroup::eEffects,
            .mModes = kBoth,
            .mDraw = DrawDisplayTopic,
            .mGetState = GetDisplayState,
        },
        {
            .mName = "renderer_topic_viewport",
            .mAbout = "renderer_topic_viewport_about",
            .mGroup = RendererTopicGroup::eEditor,
            .mModes = kEverywhere,
            .mDraw = DrawViewportTopic,
            .mGpuGroups = kViewportGroups,
        },
        {
            .mName = "renderer_topic_engine",
            .mAbout = "renderer_topic_engine_about",
            .mGroup = RendererTopicGroup::eEditor,
            .mModes = kEverywhere,
            .mDraw = DrawEngineTopic,
        },
    };

    auto RendererTopicContext::GetRayHelp( const cstr helpKey ) const -> cstr {
        return mHasRays ? helpKey :
               mHasRayPipelines ? "renderer_hybrid_effects_require_the_vulkan_or_d3d12_scene_renderer" :
                                  "renderer_hardware_ray_tracing_is_unavailable_on_this_device_backend";
    }

    auto RendererTopic::IsIn( const RendererMode mode ) const -> bool {
        return eastl::find( mModes.begin(), mModes.end(), mode ) != mModes.end();
    }

    auto GetRendererTopics() -> eastl::span<const RendererTopic> {
        return kTopics;
    }

    // =================================================
    // Picture

    static auto GetAntiAliasingHelpKey( const AntiAliasing method ) -> cstr {
        switch ( method ) {
            case AntiAliasing::eMsaa:
                return "renderer_msaa_covers_opaque_and_transparent_meshes_post_effects_text_particles";
            case AntiAliasing::eTemporal:
                return "renderer_temporal_help";
            case AntiAliasing::eDlaa:
                return "renderer_dlaa_help";
            case AntiAliasing::eSmaa:
                return "renderer_smaa_help";
            default:
                return "renderer_no_anti_aliasing_help";
        }
    }

    // How meshes are lit. MSAA draws forward whatever is chosen, so there is nothing to choose then.
    static auto DrawShadingPath( SettingsForm &form, const RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        const bool isMultisampled{ settings.mQuality.GetSceneMultisampling() != rhi::Multisampling::eMsaaX1 };
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        const bool isSupported{ device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BindlessDescriptorTables ) };
        const SettingsForm::Enabled choosable{ form, !isMultisampled && isSupported };
        auto path{ isSupported ? GetShadingPath( settings ) : ShadingPath::eForward };

        if ( form.List( "renderer_shading_path", path, context.mStandard.mShadingPath, "renderer_shading_paths",
                 isMultisampled ? "renderer_shading_path_msaa" : "renderer_shading_path_help" ) ) {
            settings.mShadingPath = path;
        }
    }

    auto DrawPictureTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        const auto &standard{ context.mStandard };

        form.List( "renderer_resolution", settings.mQuality.mResolution, standard.mQuality.mResolution, "renderer_resolutions" );

        if ( context.mMode == RendererMode::eRaster ) {
            DrawShadingPath( form, context );
        }

        form.Row( "renderer_anti_aliasing", settings.mQuality.mAntiAliasing == standard.mQuality.mAntiAliasing, GetAntiAliasingHelpKey( settings.mQuality.mAntiAliasing ),
            [&] { return DrawAntiAliasingCombo( "##Value", RenderSystem::Get()->GetGpuDevice(), settings.mQuality ); },
            [&] { settings.mQuality.mAntiAliasing = standard.mQuality.mAntiAliasing; } );

        if ( settings.mQuality.mAntiAliasing == AntiAliasing::eTemporal ) {
            auto &temporal{ settings.mTemporalAntiAliasing };
            form.List( "renderer_temporal_quality", temporal.mQuality, standard.mTemporalAntiAliasing.mQuality, "renderer_temporal_qualities", "renderer_temporal_quality_help" );

            if ( temporal.mQuality != TemporalQuality::eMedium ) {
                form.Slider( "renderer_temporal_sharpness", temporal.mSharpness, standard.mTemporalAntiAliasing.mSharpness, {} );
            }
        }

        form.Switch( "renderer_outlines", settings.mOutlinesEnabled, standard.mOutlinesEnabled, "renderer_outlines_help" );
        form.BeginAdvanced();

        if ( context.mMode == RendererMode::eRaster ) {
            const SettingsForm::Enabled deferred{ form, GetShadingPath( settings ) == ShadingPath::eDeferred };
            form.Switch( "renderer_shared_light", settings.mSharedLightEnabled, standard.mSharedLightEnabled, "renderer_shared_light_help" );
        }

        form.Switch( "renderer_soft_glints", settings.mGlintsSoftened, standard.mGlintsSoftened, "renderer_soft_glints_help" );
    }

    // =================================================
    // Geometry

    MKT_NODISCARD static auto CanDrawClusters() -> bool {
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        return device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::MeshShaders ) && device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::MeshShaders );
    }

    auto GetGeometryState( const RendererTopicContext &context ) -> eastl::string {
        const auto &settings{ context.mSettings };
        const bool isClustered{ settings.mVirtualGeometryEnabled && CanDrawClusters() && GetShadingPath( settings ) == ShadingPath::eDeferred };
        return MKT_LOC( isClustered ? "renderer_state_clusters" : "renderer_state_meshes" );
    }

    auto DrawGeometryTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &settings{ context.mSettings };
        const auto &standard{ context.mStandard };
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        const bool isSupported{ CanDrawClusters() };
        const bool isDeferred{ GetShadingPath( settings ) == ShadingPath::eDeferred };
        const bool canCompute{ isSupported && device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BufferInt64Atomics ) };

        // Meshes drawn from clusters: whether, and how much memory their clusters may take.
        form.Switch( "renderer_virtual_geometry", settings.mVirtualGeometryEnabled, standard.mVirtualGeometryEnabled,
            !isSupported ? "renderer_virtual_geometry_unsupported" : !isDeferred ? "renderer_virtual_geometry_deferred" : "renderer_virtual_geometry_help",
            isSupported && isDeferred );

        const bool isClustered{ settings.mVirtualGeometryEnabled && isSupported && isDeferred };
        form.Switch( "renderer_plant_clusters", settings.mPlantClustersEnabled, standard.mPlantClustersEnabled, "renderer_plant_clusters_help", isClustered );
        form.Slider( "renderer_lod_error", settings.mQuality.mLodError, standard.mQuality.mLodError, { .mMaximum = kMaximumLodError, .mFormat = "%.2f px" }, "renderer_lod_error_help" );

        {
            const SettingsForm::Enabled clustered{ form, isClustered };
            auto percent{ settings.mClusterMemoryShare * kPercent };

            if ( form.Slider( "renderer_cluster_memory", percent, standard.mClusterMemoryShare * kPercent,
                     { .mMinimum = kSmallestClusterMemoryShare * kPercent, .mMaximum = kLargestClusterMemoryShare * kPercent, .mFormat = "%.0f %%" },
                     "renderer_cluster_memory_help" ) ) {
                settings.mClusterMemoryShare = percent / kPercent;
            }
        }

        form.BeginAdvanced();

        // Another way to draw the same picture, to compare how long both take.
        form.Switch( "renderer_compute_clusters", settings.mComputeClustersEnabled, standard.mComputeClustersEnabled,
            canCompute ? "renderer_compute_clusters_help" : "renderer_compute_clusters_unsupported", isClustered && canCompute );
        form.Switch( "renderer_enable_frustum_culling", settings.mFrustumCullingEnabled, standard.mFrustumCullingEnabled,
            "renderer_disable_to_check_whether_camera_frustum_tests_are_hiding_geometry" );
        form.Switch( "renderer_hiz_occlusion_culling", settings.mOcclusionCullingEnabled, standard.mOcclusionCullingEnabled, "renderer_hiz_occlusion_culling_help" );
        form.Switch( "renderer_freeze_lods", settings.mView.mFreezeLods, standard.mView.mFreezeLods, "renderer_freeze_lods_help" );
    }

    // =================================================
    // What the pages work on

    MKT_NODISCARD static auto GetMode( const ISceneRenderer &renderer, const SceneRenderSettings &settings ) -> RendererMode {
        return renderer.GetType() == SceneRendererType::eCompatibility ? RendererMode::eCompatibility :
               settings.mRayTracing.mPathTracingEnabled ? RendererMode::ePathTraced : RendererMode::eRaster;
    }

    auto MakeRendererTopicContext( EditorState &state, SceneRenderSettings &settings, bool &crashTestsUnlocked ) -> RendererTopicContext {
        static const SceneRenderSettings standard{};
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        const bool hasRayPipelines{
            device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
            device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines )
        };
        const bool isModern{ device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BindlessDescriptorTables ) };
        auto &renderer{ *state.mEditorRenderer };

        return {
            .mState = state,
            .mRenderer = renderer,
            .mSettings = settings,
            .mStandard = standard,
            .mMode = GetMode( renderer, settings ),
            .mHasRayPipelines = hasRayPipelines,
            .mHasRays = hasRayPipelines && isModern,
            .mCrashTestsUnlocked = crashTestsUnlocked,
        };
    }

    auto ApplyRendererSettings( EditorState &state, const SceneRenderSettings &settings ) -> void {
        // A pick under way would read a picture of the old size.
        GetPicking( *state.mEditorRenderer ).CancelPick();
        state.mEditorRenderer->ApplySettings( settings );
        state.mResolution = settings.mQuality.mResolution;
    }

}// namespace mikoto::editor
