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

#ifndef MIKOTO_GRAPHICS_FORWARD_RENDERER_HH
#define MIKOTO_GRAPHICS_FORWARD_RENDERER_HH

#include <chrono>
#include <future>

#include <ankerl/unordered_dense.h>

#include <entt/entt.hpp>

#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/Renderer.hh>
#include <Graphics/Core/SceneRenderer.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Atmosphere/AirModule.hh>
#include <Graphics/Modules/Atmosphere/CloudsModule.hh>
#include <Graphics/Modules/Atmosphere/WeatherModule.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/HairModule.hh>
#include <Graphics/Modules/Geometry/ImpostorModule.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/Geometry/TextureRequestModule.hh>
#include <Graphics/Modules/Gui/InterfaceModule.hh>
#include <Graphics/Modules/Gui/MediaPlayer.hh>
#include <Graphics/Modules/Landscape/GrassModule.hh>
#include <Graphics/Modules/Landscape/TerrainModule.hh>
#include <Graphics/Modules/Landscape/WaterSimulationModule.hh>
#include <Graphics/Modules/Lighting/IndirectLightingModule.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/Overlays/DebugModule.hh>
#include <Graphics/Modules/Overlays/OverlayModule.hh>
#include <Graphics/Modules/Overlays/SelectionModule.hh>
#include <Graphics/Modules/PostProcessing/CameraLens.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/CaptureModule.hh>
#include <Graphics/Modules/PostProcessing/DepthOfFieldModule.hh>
#include <Graphics/Modules/PostProcessing/PostProcessModule.hh>
#include <Graphics/Modules/PostProcessing/PresentationModule.hh>
#include <Graphics/Modules/PostProcessing/TemporalModule.hh>
#include <Graphics/Modules/PostProcessing/TonemapModule.hh>
#include <Graphics/Modules/RayTracing/PathTracingModule.hh>
#include <Graphics/Modules/RayTracing/RayTracingModule.hh>
#include <Graphics/Modules/Surfaces/DecalModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>
#include <Graphics/Modules/Surfaces/SurfaceModule.hh>
#include <Graphics/Modules/Surfaces/TransparencyModule.hh>
#include <Graphics/Modules/Surfaces/UserShaderModule.hh>

#include <Rhi/GpuDevice.hh>
#include <Rhi/Types.hh>

namespace mikoto::graphics {

    class WorldRenderState;

    // =================================================
    // The modules of a view
    // =================================================

    /**
     * One view's graph and the modules that registered it. A new key gets a new state;
     * camera-dependent culling, targets and temporal histories live here, while persistent
     * geometry belongs to the world.
     */
    class WorldViewState final : public core::INonCopyable, public core::INonMoveable {
    public:
        explicit WorldViewState( const RenderGraphKey &key );

        /** What traces rays in this view; null where nothing does. */
        MKT_NODISCARD auto GetRays() const -> RayTracingModule *;

        ~WorldViewState();

    public:
        const RenderGraphKey mKey;
        const rhi::RenderResolution mTargetResolution;

        /**
         * Only transport and its denoiser use the SDK-selected input size.
         * Picking, overlays, prepass and presentation keep viewport dimensions.
         */
        const core::uint2 mTraceDimensions;

        // Scene prepass
        GeometryModule mGeometryManagement{};
        CameraModule mCameraPass{ mTargetResolution };
        PrepassModule mRenderPrepass{ mTargetResolution };
        SurfaceModule mSurfaces{ mTargetResolution };

        /** Shadows. */
        ShadowMappingModule mShadowMapping{};
        SunShadowModule mSunShadows{ rhi::GetRenderDimensions( mTargetResolution ) };

        // What the scene is made of.
        TerrainModule mTerrainModule{ mTargetResolution };
        GrassModule mGrassModule{ mTargetResolution };
        ImpostorModule mImpostorModule{ mTargetResolution };
        HairModule mHairModule{ mTargetResolution };
        TransparencyModule mTransparencyModule{ mTargetResolution };

        DecalModule mDecalModule{};
        ReflectionProbeModule mReflectionProbeModule{ mTargetResolution };
        AmbientLightModule mAmbientLight{};

        // Editor.
        MousePickingModule mMousePickingModule{ mTargetResolution };
        OutlineModule mSelectionOutline{ "SelectionOutline", mTargetResolution };

        /** The scene's OutlineComponents. */
        OutlineModule mSceneOutlines{ "Outline", mTargetResolution };

        // Lighting before shading.
        IndirectLightingModule mIndirectIlluminationModule{ mTargetResolution };
        DenoiserModule mDenoiserModule{ GetDenoiserInputSize( mKey ), rhi::GetRenderDimensions( mTargetResolution ) };

        /** Simulations */
        WaterSimulationModule mWaterSimulation{ mTargetResolution };

        /** Features of other modules ( particles ), one each, from ViewFeatureRegistry. */
        eastl::vector<eastl::unique_ptr<IViewFeature>> mFeatures{ ViewFeatureRegistry::Create( mTargetResolution ) };

        /** What the project's own shaders do. */
        UserShaderModule mUserShaders{ mTargetResolution };

        // Scene shading
        AtmosphereModule mAtmosModule{ mTargetResolution };
        VolumeModule mVolumeModule{};
        AirModule mAir{ mTargetResolution, mKey.mFogQuality };
        CloudsModule mCloudsModule{ mTargetResolution };
        WeatherModule mWeather{ mTargetResolution };

        MediaPlayer mMediaPlayer{};

        GeometryShadingModule mGeometryShading{ mTargetResolution };
        OpenPbrTablesModule mOpenPbrTables{};
        SubsurfaceScatteringModule mSubsurfaceScattering{};

        /** Environment map this graph's derived maps were made from. */
        material::MaterialHandle mSkyboxMaterial{};
        eastl::array<rhi::TextureHandle, 6> mSkyboxTextures{};
        material::SkyboxType mSkyboxType{ material::SkyboxType::eEquirectangular };
        bool mSkyboxStateInitialized{};
        core::u64 mSkyboxGraphRevision{};

        // Special effects
        GuiModule mGuiModule{ mTargetResolution };
        GameUiModule mGameUiModule{ mTargetResolution };

        // Final image.
        TonemapModule mTonemapModule{ mTargetResolution };
        TextRenderModule mTextRendering{ mTargetResolution };
        PostEffectsPass mPostEffectsPasses{ mTargetResolution };

        DisplayEffectsModule mDisplayEffectsModule{ mTargetResolution };
        TemporalModule mTemporal{ mTargetResolution, mKey.mTemporalQuality, mKey.mDlaa };
        SmaaModule mSmaa{ mTargetResolution };
        MotionBlurModule mMotionBlur{ mTargetResolution };
        FocusMeterModule mFocusMeter{};
        LightMeterModule mLightMeter{};
        LocalExposureModule mLocalExposure{};
        TextureRequestModule mTextureRequests{};
        DepthOfFieldModule mDepthOfFieldModule{ mTargetResolution };

        HelperModule mHelperModule{};
        PresentationModule mPresentationModule{ mTargetResolution };
        CaptureModule mCaptureModule{ mTargetResolution };
        ReferenceCaptureModule mReferenceCapture{};

        /** Ray tracing: each exists only in the mode that uses it. */
        eastl::unique_ptr<PathTracingModule> mPathTracing{};
        eastl::unique_ptr<RayTracingModule> mRayTracingPass{};

        /** Debug passes */
        bool mArmatureMeshesHidden{};
        /** Whether each pass the armature-only view hid was alive before, by name. */
        eastl::hash_map<eastl::string, bool> mArmatureHiddenPasses{};
        DebugModule mDebugPasses{ mTargetResolution };
        OverlayModule mOverlayModule{ mTargetResolution };
        DebugOverlayModule mDebugOverlayModule{ mTargetResolution };

        eastl::unique_ptr<FrameGraph> mFrameGraph{};

        core::Ref<WorldRenderState> mWorldState{}; /**< what the world keeps for all its views lives as long as this one needs it */
        bool mHasOutput{};            /**< there is a picture of it */

    };

    // =================================================
    // The parts of the renderer
    // =================================================

    /** Finds out what a scene needs from the graph. Keeps what it learned about materials, which rarely change. */
    class SceneRequirementScanner final {
    public:
        /** @param current the key of the graph in use: what was needed once stays. */
        MKT_NODISCARD auto Scan( const ViewInputs &inputs, const SceneEnvironment &environment, const SceneRenderSettings &settings, const RenderGraphKey &current ) -> SceneRequirements;

        /** Lets go of everything that belongs to a scene. */
        auto Clear() -> void;

    private:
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
        MKT_NODISCARD auto ScanMaterials( const scene::World *scene ) -> MaterialRequirements;

    private:
        const scene::World *mScene{};
        eastl::shared_ptr<SceneGeometryCache> mCache{};
        core::RevisionTracked::Revision mChangesRevision{};
        eastl::vector<MaterialRequirementBinding> mBindings{};
        ankerl::unordered_dense::map<const material::IMaterial *, MaterialRequirement> mMaterials{};
    };

    /** What a view shall be drawn with. */
    struct ViewRequest {
        const SceneRenderSettings &mSettings;
        SceneRendererFlags mFlags{};

        const ViewInputs &mInputs;
        const SceneEnvironment &mEnvironment;
    };

    /**
     * Builds the graph of a view, and the modules in it, in the background. The one in use stays until then. Shaders that
     * trace rays take long: meanwhile a graph without them stands in.
     */
    class ViewStateBuilder final : public core::INonCopyable, public core::INonMoveable {
    public:
        /** Has a state without a graph until Start. */
        explicit ViewStateBuilder( rhi::IGpuDevice *device, core::u32 gpuView, const RenderGraphKey &key );

        /** Builds the first graph at once; without rays, if it can't be built with them. */
        auto Start( const ViewRequest &request ) -> void;

        /** Makes ready what this frame is drawn with; false while there is nothing. */
        MKT_NODISCARD auto Update( const ViewRequest &request ) -> bool;

        /** Waits for what is being built, and lets go of everything. */
        auto Shutdown() -> void;

        /** Tries NVIDIA's network for anti-aliasing again, after it failed. */
        auto RetryDlaa() -> void;

        /** The state in use. It is another one after Update: ask each time. */
        MKT_NODISCARD auto GetState() const -> WorldViewState &;

        /** What the frame is drawn with: without rays while another graph stands in. */
        MKT_NODISCARD auto GetSettings() const -> const SceneRenderSettings &;

        MKT_NODISCARD auto IsBuilding() const -> bool;
        MKT_NODISCARD auto GetPathShaderState() const -> PathShaderState;

        /** Why the last graph could not be built; empty when it was. */
        MKT_NODISCARD auto GetError() const -> const eastl::string &;

    private:
        /** A graph compiling on a worker thread. */
        struct RenderStateBuild {
            eastl::shared_ptr<WorldViewState> mState{};
            std::future<void> mCompilation{};
            std::chrono::steady_clock::time_point mStart{};
            eastl::optional<RenderGraphKey> mFailedKey{}; /**< not tried again until the key changes */
        };

    private:
        MKT_NODISCARD auto Choose( const ViewRequest &request ) -> bool;
        MKT_NODISCARD auto FindKey( const ViewRequest &request ) -> eastl::optional<RenderGraphKey>;
        MKT_NODISCARD auto MakeKey( const SceneRequirements &requirements, core::uint2 traceDimensions, SceneRendererFlags flags ) const -> RenderGraphKey;
        MKT_NODISCARD auto GetTraceDimensions() const -> eastl::optional<core::uint2>;

        /** The features to compile for a scene that needs @p needed; none while they still change. */
        MKT_NODISCARD auto ChoosePathFeatures( core::u32 needed ) -> eastl::optional<core::u32>;

        /** Whether the state of @p key is in use; else it gets built. */
        MKT_NODISCARD auto UpdateState( const RenderGraphKey &key, const scene::World *scene, RenderStateBuild &build ) -> bool;
        MKT_NODISCARD auto CreateState( const RenderGraphKey &key, const scene::World *scene ) const -> eastl::shared_ptr<WorldViewState>;

    private:
        rhi::IGpuDevice *mDevice{};
        core::u32 mGpuView{};

        SceneRequirementScanner mScanner{};
        SceneRenderSettings mSettings{};

        eastl::shared_ptr<WorldViewState> mState{};
        RenderStateBuild mBuild{};
        eastl::string mError{};
        bool mHasDlaaFailed{};

        // Until shaders that trace are built, the scene is drawn without rays.
        RenderStateBuild mStandInBuild{};
        bool mIsStandingIn{};

        core::u32 mNeededFeatures{}; /**< the scene's, and for how many frames they have been these */
        core::u32 mSettledFrames{};
    };

    /** Picking in the view's image of actors. */
    class ViewPicking final : public IScenePicking {
    public:
        explicit ViewPicking( const ViewStateBuilder &states );

        auto CancelPick() -> void override;

        MKT_NODISCARD auto GetPickResult() -> eastl::optional<core::u32> override;
        MKT_NODISCARD auto RequestPick( const ReadPixelViewportInfo &viewport, eastl::span<const core::u64> behind ) -> bool override;
        MKT_NODISCARD auto ReadSelectionRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32> override;

    private:
        const ViewStateBuilder &mStates;
    };

    /** Pictures of the view, and the one that waits for the next frame. */
    class ViewCapture final : public ISceneCapture {
    public:
        explicit ViewCapture( const ViewStateBuilder &states );

        /** Right before the graph runs: lets it take the picture that waits. */
        auto Arm() -> void;

        MKT_NODISCARD auto RequestCapture( const CaptureRequest &request ) -> bool override;
        MKT_NODISCARD auto RequestReferenceCapture() -> bool override;
        MKT_NODISCARD auto TakeReferenceCapture() -> eastl::optional<ReferenceImage> override;

    private:
        const ViewStateBuilder &mStates;
        CaptureRequest mRequest{};
        bool mIsReferenceRequested{};
    };

    /** Numbers of the view for panels and tools. */
    class ViewDiagnostics final : public ISceneDiagnostics, public IGraphInspection {
    public:
        explicit ViewDiagnostics( const ViewStateBuilder &states, core::u32 gpuView );

        MKT_NODISCARD auto Read() const -> ViewStatistics override;
        MKT_NODISCARD auto GetRows() const -> eastl::vector<InfoOverlayRow> override;
        MKT_NODISCARD auto GetGpuView() const -> core::u32 override;

    private:
        const ViewStateBuilder &mStates;
        core::u32 mGpuView{};
    };

    // =================================================
    // The renderer
    // =================================================

    /**
     * Renders a view through one frame graph per graph key ( WorldViewState ).
     *
     * Each frame PrepareView() reads the world's environment and chooses the graph to draw with
     * ( ViewStateBuilder ). Render() works the frame out once ( ViewFrame ), lets the modules
     * prepare from it, and runs the graph.
     * The graph is registered from one pipeline description ( ForwardPipeline.cc ):
     * raster and path tracing are two ordered lists of the same steps.
     */
    class ForwardRenderer final : public ISceneRenderer {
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

        MKT_NODISCARD auto GetType() const -> SceneRendererType override;

        MKT_NODISCARD auto GetFlags() const -> SceneRendererFlags override;
        MKT_NODISCARD auto GetQuality() const -> QualityDescription override;
        MKT_NODISCARD auto GetSettings() const -> SceneRenderSettings override;

        MKT_NODISCARD auto IsPreparing() const -> bool override;
        MKT_NODISCARD auto IsRenderAvailable() const -> bool override;
        MKT_NODISCARD auto GetFinalImage() -> rhi::TextureHandle override;
        MKT_NODISCARD auto GetRenderResolution() const -> rhi::RenderResolution override;

        MKT_NODISCARD auto GetPicking() -> IScenePicking * override;
        MKT_NODISCARD auto GetCapture() -> ISceneCapture * override;
        MKT_NODISCARD auto GetDiagnostics() const -> const ISceneDiagnostics * override;
        MKT_NODISCARD auto GetGraphInspection() const -> const IGraphInspection * override;

    private:
        explicit ForwardRenderer( const SceneRendererCreateInfo &createInfo, core::u32 gpuView );

        MKT_NODISCARD auto GetRequest() const -> ViewRequest;

        /** Starts histories over that belong to another origin of the world. */
        auto FollowOrigin() -> void;

        MKT_NODISCARD auto MakeFrame( const WorldViewState &state ) -> ViewFrame;

        /** What the picture is multiplied by before tone mapping, given what its camera's settings say. */
        MKT_NODISCARD auto GetSeenExposure( core::f32 configured ) const -> core::f32;

    private:
        rhi::IGpuDevice *mDevice{};

        // What was asked for.
        ViewInputs mInputs{};
        SceneRendererFlags mFlags{};
        SceneRenderSettings mSettings{};
        SceneEnvironment mEnvironment{};

        // Who does the work.
        ViewStateBuilder mStates;

        // What editors and tools ask for.
        ViewPicking mPicking;
        ViewCapture mCapture;
        ViewDiagnostics mDiagnostics;

        CameraFocusTracker mFocus{};
        core::f32 mExposure{}; // the picture's, as far as it is known; 0 before the first frame

        // TODO: Remove this and rearchitect video rendering in world
        core::u64 mVideoRevision{};
        core::u64 mOriginRevision{};// The world origin this view's histories were built in.

        bool mIsPrepared{};
    };

    // =================================================
    // The passes ( ForwardPipeline.cc )
    // =================================================

    /**
     * Registers every pass of @p state's graph, in pipeline order for its key's mode,
     * and marks the images read outside the graph.
     */
    auto RegisterForwardPipeline( WorldViewState &state, const SceneRenderSettings &settings, rhi::IGpuDevice *device ) -> void;

    /** Gives the frame to every module of the view, in the order in which they build on each other. */
    auto PrepareForwardPipeline( WorldViewState &state, const ViewFrame &frame ) -> void;

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_FORWARD_RENDERER_HH
