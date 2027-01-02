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

#ifndef MIKOTO_GRAPHICS_SCENE_RENDERER_HH
#define MIKOTO_GRAPHICS_SCENE_RENDERER_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Flag.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/QualityDescription.hh>
#include <Graphics/Core/Renderer.hh>
#include <Graphics/Core/SparseBufferUpload.hh>
#include <Graphics/Modules/Atmosphere/AirModule.hh>
#include <Graphics/Modules/Atmosphere/Clouds.hh>
#include <Graphics/Modules/Lighting/IndirectLightingModule.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/Overlays/DebugModule.hh>
#include <Graphics/Modules/Overlays/OutlineSet.hh>
#include <Graphics/Modules/Overlays/OverlayModule.hh>
#include <Graphics/Modules/Overlays/SelectionModule.hh>
#include <Graphics/Modules/PostProcessing/CameraLens.hh>
#include <Graphics/Modules/PostProcessing/DepthOfFieldModule.hh>
#include <Graphics/Modules/PostProcessing/EffectSettings.hh>
#include <Graphics/Modules/PostProcessing/PostProcessModule.hh>
#include <Graphics/Modules/PostProcessing/PresentationModule.hh>
#include <Graphics/Modules/PostProcessing/TonemapModule.hh>
#include <Graphics/Modules/RayTracing/Denoiser.hh>
#include <Graphics/Modules/RayTracing/RayTracing.hh>
#include <Graphics/Modules/Surfaces/DecalModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>
#include <Graphics/Modules/Surfaces/SurfaceModule.hh>
#include <Graphics/Modules/Surfaces/TransparencyModule.hh>

#include <Math/CoordinateSystem.hh>

#include <Rhi/Texture.hh>
#include <Rhi/Types.hh>

#include <Scene/Camera.hh>

#include <Ui/UiTypes.hh>

namespace mikoto::scene {
    class Camera;
    class SceneCamera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class FrameGraph;
    class ISceneRenderer;
    struct ViewFrame;

    // =================================================
    // Features of other modules
    // =================================================

    /** Where in a view's frame graph a feature adds passes, in the forward pipeline's order. */
    enum class ViewFeatureStage : core::u8 {
        eSimulation,              /**< after the shadow maps, before the scene is shaded */
        eTransparencyGrid,        /**< the order-independent transparency grid's occupancy and splat stages */
        eRender,                  /**< after the scene's own transparency, before tone mapping */
        eAfterTransparencyResolve, /**< order-independent transparency: after its resolve */
        eAfterDepthOfField,       /**< raster views: over the depth of field's result ( DepthOfFieldModuleInfo ) */
    };

    /**
     * A renderer feature that lives in another module ( particles ): its part of one view. The
     * renderer makes one per view from the factories in ViewFeatureRegistry and calls these in
     * its frame, so it never names the feature.
     */
    class IViewFeature {
    public:
        /** Takes what it needs from the frame, before anything else. */
        virtual auto Prepare( const ViewFrame &frame ) -> void = 0;

        /** Before the view prepares: the feature's work in the world's own graph. */
        virtual auto PrepareWorldGraph() -> void = 0;

        /** After the world graph prepared, before the view's resources are. */
        virtual auto PrepareFrame( FrameGraph &graph ) -> void = 0;

        /** Adds the feature's passes at @p stage; @p transparencyStage is the grid's
         * kTransparencyStage* for ViewFeatureStage::eTransparencyGrid. */
        virtual auto RegisterPasses( FrameGraph &graph, ViewFeatureStage stage, core::u32 transparencyStage ) -> void = 0;

        /** The passes that draw surfaces, which the armature-only view hides. */
        MKT_NODISCARD virtual auto GetSurfacePasses() const -> eastl::span<const core::cstr> = 0;

        virtual ~IViewFeature() = default;
    };

    using ViewFeatureFactory = eastl::function<eastl::unique_ptr<IViewFeature>( rhi::RenderResolution resolution )>;

    /** The view features modules register at startup, by name, in registration order. */
    class ViewFeatureRegistry final {
    public:
        static auto Unregister( eastl::string_view name ) -> void;

        /** Adds a feature to every view made from now on. */
        static auto Register( eastl::string_view name, ViewFeatureFactory factory ) -> void;

        /** One of every registered feature, for a new view. */
        MKT_NODISCARD static auto Create( rhi::RenderResolution resolution ) -> eastl::vector<eastl::unique_ptr<IViewFeature>>;
    };

    // =================================================
    // A renderer of scenes
    // =================================================

    /** The renderers there are. The compatibility renderer also runs on Direct3D 11 and OpenGL. */
    enum class SceneRendererType : core::u32 {
        eCompatibility,
        eForwardPlus
    };

    struct SceneRendererFlagsProperties {
        using Data = core::u32;
    };

    using SceneRendererFlags = core::Flags<SceneRendererFlagsProperties>;

    /** What a renderer has to be able to do besides drawing the scene. What isn't asked for isn't made. */
    struct SceneRendererFlagsBits {
        static constexpr SceneRendererFlags None{ 0 };

        /** Other outputs than the finished image, wireframe, physics lines, volumes, armatures. */
        static constexpr SceneRendererFlags EnableDebugInfo{ BIT_SET( 0 ) };

        /** Which actor is under the mouse, and the highlight of the one something is dragged over. */
        static constexpr SceneRendererFlags EnablePicking{ BIT_SET( 1 ) };

        /** The grid and the outline of the selection. The scene's own outlines are always there. */
        static constexpr SceneRendererFlags EnableEditorOverlays{ BIT_SET( 2 ) };

        /** Pictures in files, and reference renders ( ISceneCapture ). */
        static constexpr SceneRendererFlags EnableCaptures{ BIT_SET( 3 ) };
    };

    /** How a scene renderer starts. */
    struct SceneRendererCreateInfo {
        rhi::IGpuDevice *mDevice{};
        eastl::string_view mName{};
        eastl::string_view mShaderBasePath{};

        SceneRendererType mType{ SceneRendererType::eForwardPlus };
        SceneRendererFlags mFlags{ SceneRendererFlagsBits::None };

        QualityDescription mQuality{};
        rhi::ViewportConvention mViewportConvention{ rhi::ViewportConvention::eRightHanded_OriginBottomLeft };

        auto SetName( eastl::string_view name ) -> SceneRendererCreateInfo &;
        auto SetDevice( rhi::IGpuDevice *device ) -> SceneRendererCreateInfo &;
        auto SetRendererType( SceneRendererType type ) -> SceneRendererCreateInfo &;

        /** Without any, the renderer draws the scene and nothing else, as a game needs it. */
        auto SetFlags( SceneRendererFlags flags ) -> SceneRendererCreateInfo &;

        /** Without one, the Medium preset. */
        auto SetQuality( const QualityDescription &quality ) -> SceneRendererCreateInfo &;

        auto SetViewportConvention( rhi::ViewportConvention convention ) -> SceneRendererCreateInfo &;

        MKT_NODISCARD auto Build() const -> eastl::unique_ptr<ISceneRenderer>;
    };

    /**
     * Display options of one view: what is shown at the moment, of what the renderer's flags
     * make possible. They change no graph unless noted, and they are not saved with the project:
     * each view sets its own after copying another view's settings.
     */
    struct SceneViewOptions {
        /**
         * Image presented by GetFinalImage(). Meshlet views and DLSS guide images rebuild the graph.
         * Any but the finished one needs SceneRendererFlagsBits::EnableDebugInfo.
         */
        FinalImageType mFinalImage{ FinalImageType::eTonemap_Output };

        /** Armatures and the overlays below; off for game views and previews. */
        bool mEditorOverlays{};
        bool mInfoOverlay{}; /**< rebuilds the graph: its passes exist only while it is shown */
        OverlayCorner mInfoOverlayCorner{ OverlayCorner::eBottomRight };
        bool mInfiniteGrid{};
        InfiniteGridPlane mInfiniteGridPlane{ InfiniteGridPlane::eGround };

        /** What the frame costs on the GPU Device; in any view, built games included. Rebuilds the graph when it is shown or hidden. */
        GpuOverlayDetail mGpuOverlay{ GpuOverlayDetail::eOff };
        OverlayCorner mGpuOverlayCorner{ OverlayCorner::eBottomLeft };

        /** Keeps the levels of detail of the moment it is set, to look at them from close by. */
        bool mFreezeLods{};

        /** Every mesh at one level of detail, or at its coarsest if it has fewer; empty chooses as usual. */
        eastl::optional<core::u32> mForcedLod{};

        /** Mesh edges drawn over the shaded image. */
        bool mWireframeOverlay{};

        /** Where the light meter looks, 0..1 across the picture from the top left; empty switches it off. */
        eastl::optional<core::float2> mLightMeterPoint{};

        /** One of the editor's views: the info overlay may be drawn into it. */
        bool mIsEditorView{};

        /**
         * Actors outlined as selected, with everything below them. Set by the editor for its
         * Scene view only.
         */
        eastl::vector<core::u64> mSelection{};

        /** Entity highlighted while a texture or material is dragged over it; zero for none. */
        core::u32 mHoverHighlight{};

        ArmatureDebugMode mArmatureDebugMode{ ArmatureDebugMode::eDisabled };
        physics::PhysicsDebugDrawSettings mPhysicsDebug{};
        SceneVolumeSettings mSceneVolumes{};

        /** Whether the info overlay is drawn: in the editor's views and the Game preview, never in captures or thumbnails. */
        MKT_NODISCARD auto ShowsInfo() const -> bool;
    };

    // SceneRenderSettings::mClusterMemoryShare.
    inline constexpr core::f32 kDefaultClusterMemoryShare{ 0.4f };
    inline constexpr core::f32 kSmallestClusterMemoryShare{ 0.05f };
    inline constexpr core::f32 kLargestClusterMemoryShare{ 0.8f };

    /** How opaque meshes are lit. Transparent ones are always lit while they are drawn. */
    enum class ShadingPath : core::u8 {
        eForward,  /**< lit while drawn; MSAA possible */
        eDeferred, /**< each pixel's material first, then its light, by small shaders for what it needs */
    };

    /** How a scene is drawn. Saved with the project; the Renderer panel edits it. */
    struct SceneRenderSettings {
        // Features.
        RayTracingConfiguration mRayTracing{};
        DisplayOutputSettings mDisplay{}; /**< SDR, or HDR10 with its paper white and peak */
        DenoiserSettings mDenoiser{};
        ScreenSpaceReflectionSettings mScreenSpaceReflections{};
        TransparencySettings mTransparency{};
        CloudsSettings mClouds{};
        InfiniteGridSettings mInfiniteGrid{};

        /**
         * How the world's axes are read. Only the engine's own works so far: nothing reads this yet,
         * the Renderer panel shows it without letting it change, and it isn't saved.
         */
        math::CoordinateSystem mCoordinateSystem{ math::kEngineCoordinateSystem };

        /** What costs time, and what players may choose. The rest is how the project looks. */
        QualityDescription mQuality{};

        TemporalAntiAliasingSettings mTemporalAntiAliasing{};
        MotionBlurSettings mMotionBlur{};
        bool mOutlinesEnabled{ true }; /**< of materials that have one: toon, cell and anime */
        bool mGlintsSoftened{}; /**< bumps smaller than a pixel count as roughness */
        bool mSharedLightEnabled{}; /**< deferred path: one pixel of four is lit where the light hardly changes */
        ShadowMethod mShadowMethod{ ShadowMethod::eConventional }; /**< of the sun; Vulkan and Direct3D 12 */
        core::f32 mShadowDistance{ 120.0f };
        bool mContactShadowsEnabled{ true };      /**< small ones of the sun, from the picture itself */
        core::f32 mContactShadowLength{ 0.2f };   /**< meters */

        AmbientOcclusionSettings mAmbientOcclusion{};
        BloomLook mBloom{};
        FogQuality mFogQuality{ FogQuality::eMedium };

        ChromaticAberrationSettings mChromaticAberration{};

        bool mVisualizeCascades{};
        bool mVisualizeFrustum{};
        bool mFrustumCullingEnabled{ true };
        bool mOcclusionCullingEnabled{ true };

        /** Meshes that were imported with clusters are drawn from them, at about a triangle a pixel. Deferred only. */
        bool mVirtualGeometryEnabled{ true };
        bool mPlantClustersEnabled{}; /**< those that sway in the wind, too */

        /** Clusters with triangles of a few pixels are drawn by a compute shader, where the device has 64-bit atomics. */
        bool mComputeClustersEnabled{};
        core::f32 mClusterMemoryShare{ kDefaultClusterMemoryShare }; /**< of the GPU Device's memory */

        ShadingPath mShadingPath{ ShadingPath::eDeferred }; /**< MSAA always draws forward ( GetShadingPath ) */

        /**
         * Runs compute-tagged passes (GTAO/SSAO, shadow visibility, water FFT,
         * particles) on a separate compute queue. Applied per frame; no rebuild.
         */
        bool mAsyncComputeEnabled{ true };

        /**
         * Issues one barrier in front of a run of reads of a resource instead of one per reader
         * that adds a stage or an access ( FrameGraph::PlanReadGroups ). Applied per frame; no rebuild.
         */
        bool mReadBarrierMergingEnabled{ true };

        /**
         * Records the barriers of consecutive passes that leave each other's resources alone
         * in one call ( FrameGraph::PlanBarrierGroups ). Applied per frame; no rebuild.
         */
        bool mBarrierGroupingEnabled{ true };

        /**
         * Moves every pass to the earliest place its dependencies allow, so independent passes
         * share barrier groups ( FrameGraph::OrderPassesByLevel ). Applied per frame; no rebuild.
         */
        bool mPassReorderingEnabled{ true };

        /**
         * With reordering, groups passes by workload and moves lone ones to a level of their
         * kind ( FGOptimizationBits::GroupWorkloads ). Applied per frame; rebuilds the order.
         */
        bool mWorkloadBatchingEnabled{ true };

        /**
         * For testing: one barrier per declared use of every pass, nothing merged, grouped or
         * skipped ( FGOptimizationBits::GroupBarriers and the next two ). Applied per frame; no rebuild.
         */
        bool mFineGrainedBarriersEnabled{};

        core::f32 mSelectionOutlineWidth{ 3.0f };
        core::f32 mSelectionOutlineFade{}; /**< OutlineStyle::mFade */
        core::float4 mSelectionOutlineColor{ 1.0f, 0.55f, 0.08f, 1.0f };

        /**
         * Capture views ( reflection probes ): GetFinalImage returns the linear HDR scene radiance
         * before tone mapping ( RGBA16F ) instead of the presented image. Rebuilds the graph.
         */
        bool mSceneRadianceOutput{};

        SceneViewOptions mView{};

        auto Sanitize() -> void;
    };

    /** The ray tracing configuration, with what the quality decides. */
    MKT_NODISCARD auto GetRayTracingSetup( const SceneRenderSettings &settings ) -> RayTracingSetup;

    /** Whether NVIDIA's network runs here; AntiAliasing::eDlaa falls back to our own TAA otherwise. */
    MKT_NODISCARD auto GetDlaaSupport( rhi::IGpuDevice &device ) -> rhi::DenoiserSupport;

    /** The path a view takes: MSAA needs every sample of an edge, which only drawing has. */
    MKT_NODISCARD auto GetShadingPath( const SceneRenderSettings &settings ) -> ShadingPath;

    /** What one view renders this frame. Pointers are borrowed until the next PrepareView(). */
    struct ViewInputs {
        const scene::World *mWorld{};
        const scene::SceneCamera *mCamera{};

        /** Extra camera whose frustum is drawn when SceneRenderSettings::mVisualizeFrustum is on. */
        const scene::Camera *mCullingDebugCamera{};

        /**
         * Scene-radiance views ( SceneRenderSettings::mSceneRadianceOutput ) also copy this frame's
         * image here: RGBA16F at the view's size, left sampled-ready. mRadianceTargetInitialized
         * says it was left sampled-ready before.
         */
        rhi::TextureHandle mRadianceTarget{};
        bool mRadianceTargetInitialized{};

        /** Draw only actors marked Static ( TagComponent::IsStatic ): baked reflection probe captures. */
        bool mStaticActorsOnly{};

        /**
         * Camera motion blur for path-traced sequence renders: the camera where the shutter opens.
         * Each camera sample is taken at a random time between it and mCamera; null for none.
         */
        const scene::Camera *mShutterOpen{};

        /** Whether canvases over the whole picture are drawn. A picture for a screen in the world has none. */
        bool mShowsOverlays{ true };

        // Game UI documents drawn over the image ( ui::kScreenTarget for the game's own view );
        // editor and preview views draw none.
        ui::UiTargetId mUiTarget{ ui::kNoUiTarget };
    };

    /** What a renderer takes from the world each frame; the world owns these values. */
    struct SceneEnvironment {
        material::MaterialHandle mSkybox{};
        ToneMapper mToneMapper{ ToneMapper::eAgX };
        core::f32 mIntensity{ 1.0f };
    };

    /** Reads the environment of @p world; a null world gives the defaults. */
    MKT_NODISCARD auto GetSceneEnvironment( const scene::World *world ) -> SceneEnvironment;

    /** The background a camera's clear flags select. */
    MKT_NODISCARD auto GetSceneBackground( scene::CameraClearFlags flags ) -> SceneBackgroundType;

    /** Entity picking against the view's selection image. */
    class IScenePicking {
    public:
        /** Drops the pending pick; a readback still in flight is not published. */
        virtual auto CancelPick() -> void = 0;

        /**
         * Queues an asynchronous entity-ID query.
         *
         * @param viewport Pointer position and displayed viewport rectangle, top-left origin.
         * @return True when queued. A new request replaces the previous one and its result.
         */
        /** Asks for the actor under a pixel; the answer comes with GetPickResult, some frames later.
         * @param behind actors to look through, to reach what they cover.
         */
        MKT_NODISCARD virtual auto RequestPick( const ReadPixelViewportInfo &viewport, eastl::span<const core::u64> behind = {} ) -> bool = 0;

        /**
         * Takes the latest completed pick.
         *
         * @return Entity ID, zero for a background hit, or no value while none is complete.
         */
        MKT_NODISCARD virtual auto GetPickResult() -> eastl::optional<core::u32> = 0;

        /**
         * Reads the visible entity IDs in a rectangle of the last completed ID image.
         *
         * @return Sorted unique nonzero IDs; empty when unavailable.
         */
        MKT_NODISCARD virtual auto ReadSelectionRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32> = 0;

        virtual ~IScenePicking() = default;
    };

    /** Numbers and errors of a view's last frame. What a renderer doesn't have stays empty. */
    struct ViewStatistics {
        FrameGraphStatistics mGraph{};

        /** Why the graph for the current settings could not be built; empty when it was. The renderer keeps drawing with the
         * one before meanwhile, so this explains a change that did not take effect ( path tracing, denoiser, resolution ). */
        eastl::string mGraphError{};

        // The scene.
        core::usize mSharedMaterials{};
        VirtualGeometryStatistics mClusters{}; /**< of virtual geometry; no pool while the view draws none */
        SurfaceStatistics mSurfaces{};         /**< of the deferred path; no capacity without it */
        DecalDiagnostics mDecals{};            /**< the last raster frame's binning */
        ClusterListStatistics mLightGrid{};    /**< no capacity without a grid */
        ShadowDiagnostics mShadows{};

        core::u32 mPhysicsLines{};
        core::usize mDroppedPhysicsLines{};

        // Rays.
        core::uint2 mTraceSize{};   /**< the path tracer's picture, which DLSS can make smaller than the output */
        core::u32 mPathSamples{};   /**< gathered since the last reset; 0 outside path tracing */
        bool mIsDenoiserActive{};
        PathShaderState mPathShaders{ PathShaderState::eUniversal }; /**< which shaders trace ( RayTracingConfiguration::mShaderSpecializationEnabled ) */
        eastl::string mRayTracingError{}; /**< of ray tracing or its denoiser */

        // The camera.
        eastl::optional<core::f32> mMeteredEv{};         /**< what an automatic view was last measured at, in EV100 */
        eastl::optional<LightMeterReading> mLightMeter{}; /**< at SceneViewOptions::mLightMeterPoint */
        eastl::optional<FocusReading> mFocus{};          /**< what the view's depth of field does; none with a path tracer's lens */
    };

    /** Counters and errors for diagnostics panels. */
    class ISceneDiagnostics {
    public:
        /** As of now: read again after another frame. */
        MKT_NODISCARD virtual auto Read() const -> ViewStatistics = 0;

        /** The info overlay's rows for the last frame, as text; empty where the renderer has none. */
        MKT_NODISCARD virtual auto GetRows() const -> eastl::vector<InfoOverlayRow> = 0;

        virtual ~ISceneDiagnostics() = default;
    };

    /** For whoever looks at the frame graph. */
    class IGraphInspection {
    public:
        /** The renderer's view in GPU profiles ( GpuView::mID ). */
        MKT_NODISCARD virtual auto GetGpuView() const -> core::u32 = 0;

        virtual ~IGraphInspection() = default;
    };

    /**
     * Renders one view of a world: editor viewports, game views, captures, previews.
     *
     * The view gives its world and camera to PrepareView() and then calls Render(). The
     * world supplies the environment ( GetSceneEnvironment ) and the camera its look
     * ( scene::CameraLook ); everything else comes from SceneRenderSettings. Picking,
     * diagnostics and graph inspection are optional capabilities, null when unsupported.
     */
    /** Colour channels of a ReferenceImage pixel. */
    inline constexpr core::u32 kReferenceChannels{ 3 };

    /**
     * The path tracer's accumulated radiance, read back for a reference render.
     * Linear RGB in the renderer's working space, the running mean of every sample per
     * pixel before denoising, exposure and tone mapping. Rows run from the top.
     */
    struct ReferenceImage {
        core::u32 mWidth{};
        core::u32 mHeight{};
        eastl::vector<core::f32> mRgb{}; /**< kReferenceChannels floats per pixel */

        /**
         * A path-traced capture's first-hit AOVs ( PathAovs ), empty otherwise. Diffuse and specular
         * albedo ( the denoisers' guides ) and the unit world normal have kReferenceChannels floats per
         * pixel; the mean hit distance along the camera ray ( infinity where no sample hit ) and the
         * share of samples that hit a surface have one.
         */
        eastl::vector<core::f32> mAlbedo{};
        eastl::vector<core::f32> mSpecularAlbedo{};
        eastl::vector<core::f32> mNormal{};
        eastl::vector<core::f32> mDepth{};
        eastl::vector<core::f32> mCoverage{};
    };

    /** A picture to take of the next frame. */
    struct CaptureRequest {
        /** The PNG file, written once the frame has finished on the GPU Device. */
        filesystem::Path mFile{};

        /** The picture is made smaller, by a whole factor, until it is no higher; 0 keeps its size. */
        core::u32 mMaxHeight{};

        /** Whether the console says where the file is. */
        bool mIsAnnounced{ true };
    };

    /** Takes pictures of what a scene renderer drew. */
    class ISceneCapture {
    public:
        /**
         * Saves the next rendered frame, as presented and without the info overlay, to a PNG file.
         *
         * @return False while an earlier capture is still in flight.
         */
        MKT_NODISCARD virtual auto RequestCapture( const CaptureRequest &request ) -> bool = 0;

        /**
         * Reads the view's scene-linear radiance back after the next rendered frame: the path
         * tracer's accumulation, or raster's HDR colour before post effects and tone mapping.
         *
         * @return False while an earlier reference capture is still in flight.
         */
        MKT_NODISCARD virtual auto RequestReferenceCapture() -> bool = 0;

        /** The finished reference capture, once; empty until it has been read back. */
        MKT_NODISCARD virtual auto TakeReferenceCapture() -> eastl::optional<ReferenceImage> = 0;

        virtual ~ISceneCapture() = default;
    };

    /** Draws one view of a world. Every viewport has its own. */
    class ISceneRenderer : public IRenderer {
    public:
        /** Creates the passes and resources for the current settings; call before Render(). */
        virtual auto Initialize() -> void override = 0;

        /** Releases this renderer's state; the device stays owned by the caller. */
        virtual auto Shutdown() -> void override = 0;

        /**
         * Binds this frame's world and camera and prepares the shared world data.
         * Call after World::Update() and before Render(). Changing worlds hides the old image.
         */
        virtual auto PrepareView( const ViewInputs &inputs ) -> void = 0;

        /** Renders the prepared view; it never advances the world. */
        virtual auto Render() -> void = 0;

        /**
         * Replaces the settings. Values are sanitized and limited to device support; graph
         * changes are built in the background and take effect when ready ( IsPreparing ).
         */
        virtual auto ApplySettings( SceneRenderSettings settings ) -> void = 0;

        /**
         * Changes the quality alone, from the next frame on. It is a part of the settings, so
         * ApplySettings replaces it.
         */
        virtual auto SetQuality( const QualityDescription &quality ) -> void = 0;

        /**
         * Changes what the renderer is able to do. A graph with it is built in the background, and starts
         * the histories of pictures over: for switching something on now and then, not for every frame.
         */
        virtual auto SetFlags( SceneRendererFlags flags ) -> void = 0;

        /** Restarts progressive path-tracing accumulation. */
        virtual auto ResetPathAccumulation() -> void = 0;

        /** Hides the current image until a frame of the next world is rendered. */
        virtual auto InvalidateSceneOutput() -> void = 0;

        /** Which implementation this is; the compatibility renderer has fewer features. */
        MKT_NODISCARD virtual auto GetType() const -> SceneRendererType = 0;

        /** The settings, including changes not yet built. */
        MKT_NODISCARD virtual auto GetSettings() const -> SceneRenderSettings = 0;

        MKT_NODISCARD virtual auto GetQuality() const -> QualityDescription = 0;

        /** What was asked for, including what isn't built yet. */
        MKT_NODISCARD virtual auto GetFlags() const -> SceneRendererFlags = 0;

        /**
         * Gets the image selected by SceneViewOptions::mFinalImage.
         *
         * @return Its texture, or empty when there is no image yet. Does not wait for the GPU.
         */
        MKT_NODISCARD virtual auto GetFinalImage() -> rhi::TextureHandle = 0;

        /** The resolution of the active graph; a requested change shows once it is built. */
        MKT_NODISCARD virtual auto GetRenderResolution() const -> rhi::RenderResolution = 0;

        /** True while a graph change is pending; only a frame of the same world stays visible. */
        MKT_NODISCARD virtual auto IsPreparing() const -> bool = 0;

        /** True once initialized and able to produce an image. */
        MKT_NODISCARD virtual auto IsRenderAvailable() const -> bool = 0;

        // Null as long as the graph in use lacks what the flags ask for: ask each time.
        MKT_NODISCARD virtual auto GetPicking() -> IScenePicking * = 0;
        MKT_NODISCARD virtual auto GetCapture() -> ISceneCapture * = 0;

        MKT_NODISCARD virtual auto GetDiagnostics() const -> const ISceneDiagnostics * = 0;
        MKT_NODISCARD virtual auto GetGraphInspection() const -> const IGraphInspection * = 0;

        /**
         * Starts a renderer description; set the device and call Build().
         *
         * @return Builder defaulting to ForwardPlus, 1080p and single-sample rendering.
         */
        MKT_NODISCARD static auto Create() -> SceneRendererCreateInfo;
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_SCENE_RENDERER_HH
