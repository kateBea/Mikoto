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

#ifndef MIKOTO_GRAPHICS_WATER_SIMULATION_MODULE_HH
#define MIKOTO_GRAPHICS_WATER_SIMULATION_MODULE_HH

#include <EASTL/fixed_vector.h>
#include <EASTL/unordered_map.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Landscape/WaterWorld.hh>
#include <Graphics/Modules/Overlays/OutlineSet.hh>

#include <Rhi/Types.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class GeometryShadingModule;
    class TerrainModule;
    struct ViewFrame;
    class WorldRenderState;

    // =================================================
    // What is seen through water
    // =================================================

    /** The captures see this many times the view's width and height ( GetWaterRefractionCamera ). */
    inline constexpr core::f32 kWaterRefractionGuardBand{ 2.0f };

    using WaterRefractionPlanes = eastl::fixed_vector<core::float4, 4, true>;

    /** What is behind a water's surface. */
    struct WaterRefractionLayer {
        FGTextureHandle mColor{};
        FGTextureHandle mDepth{};

        FGBufferHandle mPlane{};
        FGBufferHandle mFrame{};

        core::u32 mView{}; /**< view of WaterRefractionInfo::mViews */
        core::u32 mWidth{};
        core::u32 mHeight{};
    };

    /** The pictures behind every water of a view. */
    struct WaterRefractionInfo {
        eastl::vector<WaterRefractionLayer> mLayers{};
        const GeometryViewBatch *mViews{}; /**< one camera-table view per layer, clipped to its water */
        core::u32 mWidth{};
        core::u32 mHeight{};
    };

    /** Per-view underwater backgrounds. Coplanar water surfaces share one layer. */
    class WaterRefractionModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Water" };

        explicit WaterRefractionModule( rhi::RenderResolution resolution );

        auto Prepare( const ViewFrame &frame ) -> void;

        /** Configures capture resolution before graph registration.
         * @param scale Linear resolution relative to the main view, in [0.25, 1].
         */
        auto SetResolutionScale( core::f32 scale ) -> void;

        auto RegisterPasses( FrameGraph &graph, GeometryShadingModule &geometry,
            TerrainModule &terrain, core::u32 capacity ) -> void;

        /** Finds the shared capture for a water actor.
         * @param world Water-local to world transform.
         * @return Capture index, or the invalid index when refraction is disabled.
         */
        MKT_NODISCARD auto GetLayerIndex( const core::float4x4 &world ) const -> core::u32;

        /** Collects enabled water planes without allocating GPU resources.
         * @param world Borrowed world; null produces an empty collection.
         * @return Unique normalized planes, retaining first-appearance order.
         */
        MKT_NODISCARD static auto GetPlanes( const scene::World *world ) -> WaterRefractionPlanes;

        /** Gets the mean surface plane from the water actor's transform.
         * @param world Water-local to world transform.
         * @return Normalized world plane, with positive distance above water.
         */
        MKT_NODISCARD static auto GetPlane( const core::float4x4 &world ) -> core::float4;

    private:
        WaterRefractionPlanes mPlanes{};
        GeometryViewBatch mViews{};
        const scene::Camera *mCamera{};
        core::f32 mResolutionScale{ .5f };
        core::f32 mLodError{};
        rhi::RenderResolution mResolution{};
    };

    // =================================================
    // Waves
    // =================================================

    // https://alextardif.com/Water.html
    // https://alextardif.com/Water.html
    // https://keobkeig.dev/tutorials/realistic-water-tutorial

    /** The water's resources in the graph. */
    struct WaterSimulationModuleInfo {
        // The surface.
        FGBufferHandle mVertices{};
        FGBufferHandle mIndices{};
        FGBufferHandle mWaves{};
        FGBufferHandle mSurfaces{};

        // Shore waves.
        FGBufferHandle mCoast{};
        FGBufferHandle mCoastHistory{};
        FGBufferHandle mCoastScratch{};

        FGBufferHandle mInteractors{};
        FGBufferHandle mPatches{}; /**< Quadtree nodes of every plane drawn this frame. */

        // Wakes.
        FGBufferHandle mWake{};       /**< Wake height per coast cell ( WaterWake_Comp ). */
        FGBufferHandle mWakeSources{}; /**< Wake point sources of every plane, in water-local space. */

        FGBufferHandle mRivers{};  /**< The strips of every river ( RiverVertex ). */
        FGBufferHandle mDryAreas{}; /**< Places no water shows in ( WaterDryArea ). */

        FGBufferHandle mFftDisplacement{}; /**< Imported from WaterWorld. */
        FGBufferHandle mFftGradients{};

        // The scene behind the water.
        FGTextureHandle mSceneColor{};
        FGTextureHandle mSceneDepth{};

        FGSamplerHandle mSampler{};
        FGSamplerHandle mArtSampler{};
        FGPipelineHandle mPipeline{};
    };

    /** Draws seas, lakes and rivers with their wakes, foam and spray. */
    class WaterSimulationModule final : public IActorDrawer {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Water" };

        /** One simulated water plane; its index is its record in WaterSimulationModuleInfo::mSurfaces. */
        struct Plane {
            entt::entity mEntity{ entt::null };
            core::RevisionTracked::Revision mRevision{};

            // Its range in the shared buffers.
            core::u32 mFirstVertex{};
            core::u32 mFirstIndex{};
            core::u32 mIndexCount{};

            core::u32 mPatchCount{}; /**< Quadtree nodes this frame; zero draws the authored grid. */
            core::u32 mWakeCount{}; /**< Wake sources over this plane this frame. */

            /** A river instead of a plane: its strip in WaterSimulationModuleInfo::mRivers. */
            bool mIsRiver{};
            core::u32 mFirstRiverVertex{};
            core::u32 mRiverRows{};

            core::float2 mDimensions{};
            core::float2 mResolution{};

            // Shore waves, as last simulated.
            core::float2 mCoastOrigin{};
            core::float4x4 mCoastWorld{ 1.0f };
            core::f64 mCoastTime{};
            bool mCoastInitialized{};
            core::u32 mCoastSteps{ 1 };

            /** Shore waves, as they will be after this frame. */
            core::float2 mPendingCoastOrigin{};
            core::float4x4 mPendingCoastWorld{ 1.0f };
            core::f64 mPendingCoastTime{};

            core::f64 mOceanTime{};
            core::f64 mPendingOceanTime{};
        };

        explicit WaterSimulationModule( rhi::RenderResolution resolution );

        /** Planes, waves, FFT, coast and interactors: the world's water, independent of this view's colour. */
        auto RegisterSimulation( FrameGraph &graph ) -> void;
        /** Copies the lit scene, which the surface refracts and reflects; after RegisterSimulation. */
        auto RegisterSceneCopy( FrameGraph &graph ) -> void;
        /** The raster water surface over this view; after RegisterSceneCopy. */
        auto RegisterSurface( FrameGraph &graph ) -> void;
        /** What a camera under water sees through; after all that the water should tint. */
        auto RegisterMedium( FrameGraph &graph ) -> void;
        /** Keeps this frame's coast field for the next one; after every reader of the history. */
        auto RegisterCoastHistory( FrameGraph &graph ) -> void;
        /** Adds the ocean FFT to the world's graph once the world has FFT water. */
        auto PrepareWorldGraph() -> void;
        /** Publishes results only after the view graph was successfully submitted. */
        auto CommitSimulation() -> void;

        auto Prepare( const ViewFrame &frame ) -> void;

        MKT_NODISCARD auto CanDrawActors( FrameGraph &graph ) const -> bool override;
        auto SetActorShaders( FGPipelineDescription &pipeline ) const -> void override;
        auto DeclareActorReads( FrameGraph &graph, FGTask &task ) const -> void override;
        auto DrawActors( RasterContext &context, core::Blackboard &blackboard, const ActorMask &mask ) const -> void override;

        /** Gets the per-view background capture used by surface refraction.
         * @return Borrowed module owned by this water simulation view.
         */
        MKT_NODISCARD auto GetRefraction() -> WaterRefractionModule &;

        MKT_NODISCARD auto GetTracedGrid( entt::entity water ) const -> core::uint2;
        /** The points a traced water has across and along, whatever it is; none when it cannot be traced. */
        MKT_NODISCARD static auto GetTracedGrid( const scene::World &world, entt::entity water ) -> core::uint2;

        /** Planes this view simulated last, filtered once per frame by WaterSimulation_Prepare. */
        MKT_NODISCARD auto GetPlanes() const -> const eastl::vector<Plane> &;

        /** Whether the world has water at all; GetPlanes is this frame's only once the simulation prepared. */
        MKT_NODISCARD auto HasWater() const -> bool;

        /** Whether the lens may be under water in this frame; known once the simulation prepared. */
        MKT_NODISCARD auto IsCameraUnderwater() const -> bool;

        ~WaterSimulationModule() override;

    private:
        // [Internal types]
        struct InteractorHistory {
            core::float3 mPosition{};
            core::float3 mVelocity{};
            core::f64 mTime{};
        };
        struct WakeSource {
            core::float3 mPosition{};// World position where the interactor passed.
            core::f64 mBirth{};      // Preview time of the drop.
            core::f32 mRadius{};     // Interactor radius, metres.
            core::f32 mStrength{};   // Displaced volume, cubic metres.
        };
        // What a river's strip was made from.
        struct RiverSource {
            entt::entity mEntity{ entt::null };
            eastl::shared_ptr<const scene::RiverCourse> mCourse{};
            eastl::shared_ptr<const scene::RiverFlow> mFlow{};
            core::RevisionTracked::Revision mRevision{};

            auto operator==( const RiverSource & ) const -> bool = default;
        };

    private:
        // [Internal usage]
        auto FilterWaterSimulators( TransferContext &ctx, core::Blackboard &blackboard ) -> void;
        auto RegisterCoastPass( FrameGraph &graph ) -> void;
        auto RegisterWakePass( FrameGraph &graph ) -> void;
        /** Drops wake sources along moving interactors' paths and retires old ones. */
        auto EmitWakeSources( core::f64 time ) -> void;
        /** Writes every river's strip again when one of them changed. */
        auto UpdateRiverStrips( TransferContext &ctx, FGBufferHandle target ) -> void;

    private:
        BufferUploadBatch mUploads{};
        eastl::vector<Plane> mPlanes{};
        core::Ref<WorldRenderState> mWorldState{};
        WaterWorld *mWater{};
        eastl::unordered_map<entt::entity, InteractorHistory> mInteractorHistory{};
        eastl::vector<WakeSource> mWakeSources{};
        // Where each moving interactor last dropped a source.
        eastl::unordered_map<entt::entity, core::float3> mWakeEmitters{};
        eastl::vector<RiverSource> mRiverSources{};

        const scene::World *mScene{ nullptr };
        const scene::Camera *mCamera{ nullptr };
        WaterRefractionModule mRefraction;
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_WATER_SIMULATION_MODULE_HH
