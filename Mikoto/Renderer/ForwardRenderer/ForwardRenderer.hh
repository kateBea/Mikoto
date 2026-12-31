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


#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_HH

#include <chrono>
#include <future>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>
#include <entt/entt.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CameraFocus.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Core/WorldViewState.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    /**
     * Renders a view through one frame graph per graph key ( WorldViewState ).
     *
     * Each frame PrepareView() reads the world's environment and the camera's look, works
     * out the graph key from the settings and the scene, swaps in a graph built in the
     * background when its key is current, and pushes the frame's values into the modules.
     * The graph is registered from one pipeline description ( ForwardPipeline.cc ):
     * raster and path tracing are two ordered lists of the same steps.
     */
    class ForwardRenderer final : public ISceneRenderer, public IScenePicking, public ISceneDiagnostics, public IGraphInspection, public ISceneCapture {
    public:
        explicit ForwardRenderer( const SceneRendererCreateInfo &createInfo );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        auto Render() -> void override;
        auto PrepareView( const ViewInputs &inputs ) -> void override;

        auto SetFlags( SceneRendererFlags flags ) -> void override;
        auto SetQuality( const QualityDescription &quality ) -> void override;
        auto ApplySettings( SceneRenderSettings settings ) -> void override;

        auto ResetPathAccumulation() -> void override;
        auto InvalidateSceneOutput() -> void override;

        /** IScenePicking */
        auto CancelPick() -> void override;

        MKT_NODISCARD auto GetType() const -> SceneRendererType override { return SceneRendererType::eForwardPlus; }

        MKT_NODISCARD auto GetFlags() const -> SceneRendererFlags override;
        MKT_NODISCARD auto GetQuality() const -> QualityDescription override;
        MKT_NODISCARD auto GetSettings() const -> SceneRenderSettings override;

        MKT_NODISCARD auto IsPreparing() const -> bool override;
        MKT_NODISCARD auto IsRenderAvailable() const -> bool override;
        MKT_NODISCARD auto GetFinalImage() -> rhi::TextureHandle override;
        MKT_NODISCARD auto GetRenderResolution() const -> rhi::RenderResolution override;

        MKT_NODISCARD auto GetPicking() -> IScenePicking * override;
        MKT_NODISCARD auto GetCapture() -> ISceneCapture * override;
        MKT_NODISCARD auto GetDiagnostics() const -> const ISceneDiagnostics * override { return this; }
        MKT_NODISCARD auto GetGraphInspection() const -> const IGraphInspection * override { return this; }

        /** ISceneCapture */
        MKT_NODISCARD auto RequestCapture( const filesystem::Path &file ) -> bool override;
        MKT_NODISCARD auto RequestReferenceCapture() -> bool override;
        MKT_NODISCARD auto TakeReferenceCapture() -> eastl::optional<ReferenceImage> override;

        MKT_NODISCARD auto GetPickResult() -> eastl::optional<core::u32> override;
        MKT_NODISCARD auto RequestPick( const ReadPixelViewportInfo &viewport, eastl::span<const core::u64> behind ) -> bool override;
        MKT_NODISCARD auto ReadSelectionRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32> override;

        /** ISceneDiagnostics */
        MKT_NODISCARD auto GetStatistics() const -> FrameGraphStatistics override;
        MKT_NODISCARD auto GetShadowDiagnostics() const -> const ShadowDiagnostics & override;
        MKT_NODISCARD auto GetDecalDiagnostics() const -> DecalDiagnostics override;
        MKT_NODISCARD auto GetLightGridStatistics() const -> ClusterListStatistics override;
        MKT_NODISCARD auto GetSurfaceStatistics() const -> SurfaceStatistics override;
        MKT_NODISCARD auto GetClusterStatistics() const -> VirtualGeometryStatistics override;
        MKT_NODISCARD auto GetSharedMaterialCount() const -> core::usize override;
        MKT_NODISCARD auto GetPhysicsDebugLineCount() const -> core::u32 override;
        MKT_NODISCARD auto GetDroppedPhysicsDebugLineCount() const -> core::usize override;
        MKT_NODISCARD auto GetPathSampleCount() const -> core::u32 override;
        MKT_NODISCARD auto IsDenoiserActive() const -> bool override;
        MKT_NODISCARD auto GetPathShaderState() const -> PathShaderState override;
        MKT_NODISCARD auto GetRayTracingError() const -> const eastl::string & override;
        MKT_NODISCARD auto GetRenderStateError() const -> const eastl::string & override;
        MKT_NODISCARD auto GetTraceDimensions() const -> core::uint2 override;
        MKT_NODISCARD auto GetStatisticsRows() const -> eastl::vector<InfoOverlayRow> override;
        MKT_NODISCARD auto GetMeteredEv() const -> eastl::optional<core::f32> override;
        MKT_NODISCARD auto GetLightMeterReading() const -> eastl::optional<LightMeterReading> override;
        MKT_NODISCARD auto GetFocus() const -> eastl::optional<FocusReading> override;

        /** IGraphInspection */
        MKT_NODISCARD auto GetGpuView() const -> core::u32 override;
        MKT_NODISCARD auto GetNodeControl() const -> const FGNodeControl & override;
        MKT_NODISCARD auto GetPassStatistics() const -> const ankerl::unordered_dense::map<eastl::string, FGNodeStatistics> & override;

    private:
        // [Internal types]

        /** What the scene needs from the graph, worked out each frame. */
        struct SceneRequirements {
            bool mEnvironment{};
            bool mSubsurface{};
            bool mBehindHair{}; // drawn characters whose brows or eyes show through their hair

            // Volumes.
            bool mFog{};
            bool mWeather{};
            bool mSmoke{};
            bool mHaze{};
            core::u32 mCloudVolumes{};
            bool mCloudLighting{};// Light caches and shadow maps: raster views, or grass under path tracing.

            core::u32 mWaterRefractionPlanes{};
            bool mTerrainVirtualTexture{};
            bool mProbeBake{}; // a probe volume is being baked

            bool mDarkView{}; // darker than half floats have steps for
            bool mGameUiLayers{};
            UserShaderRequirements mUserShaders{};
            core::u32 mPathFeatures{}; // kPathFeature*, as far as the scene tells before it is traced
        };

        /** A graph compiling on a worker thread. */
        struct RenderStateBuild {
            eastl::shared_ptr<WorldViewState> mState{};
            std::future<void> mCompilation{};
            std::chrono::steady_clock::time_point mStart{};
            eastl::optional<RenderGraphKey> mFailedKey{}; /**< not tried again until the key changes */
        };

        /** What the materials of a scene need. */
        struct MaterialRequirements {
            bool mSubsurface{};
            bool mBehindHair{};
            core::u32 mPathFeatures{};
        };

        struct MaterialRequirementBinding {
            entt::entity mEntity{ entt::null };
            const material::IMaterial *mSource{};
        };

        struct MaterialRequirement {
            material::MaterialHandle mSource{};
            core::RevisionTracked::Revision mRevision{};
            core::usize mBindings{};
            bool mNeedsSubsurface{};
            bool mNeedsBehindHair{};
            core::u32 mPathFeatures{};
        };

    private:
        // [Internal usage]
        auto ActivateRenderState( eastl::shared_ptr<WorldViewState> state ) -> void;

        // Scene requirements.
        auto ClearMaterialRequirementCache() -> void;

        // Frame preparation.
        auto BindView() -> void;
        auto BindFilmShift() -> void;
        auto ApplyViewOptions() -> void;
        auto SetSkyboxMaterial( material::MaterialHandle material ) -> void;
        auto PrepareAir( core::f32 environmentScale ) -> void;
        auto PrepareSurfaceEnvironmentFrame( bool atmosphereChanged ) -> void;
        auto ApplyFrameSettings( const SceneEnvironment &environment ) -> void;
        auto PrepareRasterFrame( const rhi::TextureHandle &environment, core::f32 environmentScale ) -> void;
        auto PreparePathTracingFrame( const rhi::TextureHandle &environment, core::f32 environmentScale ) -> bool;

        // Graph state.
        MKT_NODISCARD auto HasRayTracingPipelines() const -> bool;
        MKT_NODISCARD auto HasRayQueries() const -> bool;
        MKT_NODISCARD auto CanDrawClusters() const -> bool;
        MKT_NODISCARD auto CanComputeClusters() const -> bool;
        MKT_NODISCARD auto GetRequestedTraceDimensions() const -> eastl::optional<core::uint2>;

        /** Makes ready what this frame is drawn with; false while there is nothing. */
        MKT_NODISCARD auto PrepareRenderState( const scene::World *scene ) -> bool;

        /** Whether the state of @p key is in use; else it gets built. */
        MKT_NODISCARD auto UpdateRenderState( const RenderGraphKey &key, RenderStateBuild &build ) -> bool;

        /** The features to compile for a scene that needs @p needed; none while they still change. */
        MKT_NODISCARD auto ChoosePathFeatures( core::u32 needed ) -> eastl::optional<core::u32>;
        MKT_NODISCARD auto FindGraphKey( const scene::World *scene ) -> eastl::optional<RenderGraphKey>;
        MKT_NODISCARD auto CreateRenderState( const RenderGraphKey &key ) -> eastl::shared_ptr<WorldViewState>;
        MKT_NODISCARD auto MakeGraphKey( const SceneRequirements &requirements, core::uint2 traceDimensions ) const -> RenderGraphKey;

        MKT_NODISCARD auto GetMaterialRequirements( const scene::World *scene ) -> MaterialRequirements;
        MKT_NODISCARD auto GetSceneRequirements( const scene::World *scene ) -> SceneRequirements;

        MKT_NODISCARD auto GetEnvironmentScale() const -> core::f32;

        /** What the picture is multiplied by before tone mapping, given what its camera's settings say. */
        MKT_NODISCARD auto GetSeenExposure( core::f32 configured ) const -> core::f32;
        MKT_NODISCARD auto GetFrameRayTracing() const -> RayTracingSetup;
        MKT_NODISCARD auto GetFrameDenoiserSettings() const -> DenoiserSettings;
        MKT_NODISCARD auto GetEnvironmentFaces() const -> eastl::array<rhi::TextureHandle, 6>;

    private:
        rhi::IGpuDevice *mDevice{};
        core::u32 mGpuView{};
        SceneRendererFlags mFlags{};
        SceneRenderSettings mRequested{}; // what ApplySettings was given
        SceneRenderSettings mSettings{};  // what the frame is drawn with: without rays while their shaders are built
        bool mHasDlaaFailed{};

        // A requested capture, armed on the next rendered frame.
        filesystem::Path mCaptureFile{};
        bool mReferenceCaptureRequested{};

        ViewInputs mInputs{};
        SceneEnvironment mEnvironment{};
        CameraFocusTracker mFocus{};
        core::f32 mExposure{}; // the picture's, as far as it is known; 0 before the first frame
        const scene::World *mLastRenderedScene{};

        eastl::shared_ptr<WorldViewState> mState{};
        RenderStateBuild mBuild{};
        eastl::string mRenderStateError{};// Why the last one failed.

        // Until shaders that trace are built, the scene is drawn without rays.
        RenderStateBuild mStandInBuild{};
        bool mIsStandingIn{};

        core::u32 mNeededFeatures{}; // the scene's, and for how many frames they have been these
        core::u32 mSettledFrames{};

        // TODO: Remove this and rearchitect video rendering in world
        core::u64 mVideoRevision{};
        core::u64 mOriginRevision{};// The world origin this view's histories were built in.

        // Material scan for the subsurface requirement.
        const scene::World *mRequirementScene{};
        eastl::shared_ptr<SceneGeometryCache> mRequirementCache{};
        core::RevisionTracked::Revision mRequirementChangesRevision{};
        eastl::vector<MaterialRequirementBinding> mRequirementBindings{};
        ankerl::unordered_dense::map<const material::IMaterial *, MaterialRequirement> mMaterialRequirements{};

        bool mViewPrepared{};
        bool mHasSceneOutput{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_HH
