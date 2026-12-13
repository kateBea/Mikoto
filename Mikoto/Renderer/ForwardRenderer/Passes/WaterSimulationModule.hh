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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_WATER_SIMULATION_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_WATER_SIMULATION_MODULE_HH

#include <EASTL/vector.h>
#include <EASTL/unordered_map.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/WaterRefractionModule.hh>
#include <Renderer/ForwardRenderer/WaterSpectrum.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Water/WaterWorld.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    // https://alextardif.com/Water.html
    // https://alextardif.com/Water.html
    // https://keobkeig.dev/tutorials/realistic-water-tutorial

    class WorldRenderState;

    struct WaterSimulationModuleInfo {
        FGBufferHandle mVertices{};
        FGBufferHandle mIndices{};
        FGBufferHandle mWaves{};
        FGBufferHandle mSurfaces{};
        FGBufferHandle mCoast{};
        FGBufferHandle mCoastHistory{};
        FGBufferHandle mCoastScratch{};
        FGBufferHandle mInteractors{};
        FGBufferHandle mPatches{};// Quadtree nodes of every plane drawn this frame.
        FGBufferHandle mWake{};       // Wake height per coast cell ( WaterWake_Comp ).
        FGBufferHandle mWakeSources{};// Wake point sources of every plane, in water-local space.
        FGBufferHandle mFftDisplacement{};// Imported from WaterWorld.
        FGBufferHandle mFftGradients{};
        FGTextureHandle mSceneColor{};
        FGTextureHandle mSceneDepth{};
        FGSamplerHandle mSampler{};
        FGSamplerHandle mArtSampler{};
        FGPipelineHandle mPipeline{};
    };

    class WaterSimulationModule final {
    public:
        explicit WaterSimulationModule( rhi::RenderResolution resolution );

        ~WaterSimulationModule();

        /** Registers the simulation, then the raster surface ( RegisterSimulation + RegisterRender ). */
        auto RegisterWaterSimulation( FrameGraph &graph, bool hdr = false ) -> void;
        /** Planes, waves, FFT, coast and interactors: the world's water, independent of this view's colour. */
        auto RegisterSimulation( FrameGraph &graph ) -> void;
        /** The raster water surface and underwater medium over this view; after RegisterSimulation. */
        auto RegisterRender( FrameGraph &graph, bool hdr ) -> void;
        /** Keeps this frame's coast field for the next one; after every reader of the history. */
        auto RegisterCoastHistory( FrameGraph &graph ) -> void;
        /** Adds the ocean FFT to the world's graph once the world has FFT water. */
        auto PrepareWorldGraph() -> void;
        /** Publishes results only after the view graph was successfully submitted. */
        auto CommitSimulation() -> void;

        auto SetCamera( const scene::Camera *camera ) -> void;
        auto SetScene( const scene::World *scene ) -> void;

        /** Gets the per-view background capture used by surface refraction.
         * @return Borrowed module owned by this water simulation view.
         */
        MKT_NODISCARD auto GetRefraction() -> WaterRefractionModule &;

    private:
        auto FilterWaterSimulators( TransferContext &ctx, core::Blackboard &blackboard ) -> void;
        auto RegisterUnderwaterPass( FrameGraph &graph ) -> void;
        auto RegisterCoastPass( FrameGraph &graph ) -> void;
        MKT_NODISCARD auto IsCameraUnderwater() const -> bool;
        auto RegisterWakePass( FrameGraph &graph ) -> void;
        /** Drops wake sources along moving interactors' paths and retires old ones. */
        auto EmitWakeSources( core::f64 time ) -> void;

    public:
        // One simulated water plane; its index is its record in WaterSimulationModuleInfo::mSurfaces.
        struct Plane {
            entt::entity mEntity{ entt::null };
            core::RevisionTracked::Revision mRevision{};
            core::u32 mFirstVertex{};
            core::u32 mFirstIndex{};
            core::u32 mIndexCount{};
            core::u32 mPatchCount{};// Quadtree nodes this frame; zero draws the authored grid.
            core::u32 mWakeCount{}; // Wake sources over this plane this frame.
            core::float2 mDimensions{};
            core::float2 mResolution{};
            core::float2 mCoastOrigin{};
            core::float4x4 mCoastWorld{ 1.0f };
            core::f64 mCoastTime{};
            bool mCoastInitialized{};
            core::u32 mCoastSteps{ 1 };
            core::float2 mPendingCoastOrigin{};
            core::float4x4 mPendingCoastWorld{ 1.0f };
            core::f64 mPendingCoastTime{};
            core::f64 mOceanTime{};
            core::f64 mPendingOceanTime{};
        };

        /** Planes this view simulated last, filtered once per frame by WaterSimulation_Prepare. */
        MKT_NODISCARD auto GetPlanes() const -> const eastl::vector<Plane> &;

    private:
        BufferUploadBatch mUploads{};
        eastl::vector<Plane> mPlanes{};
        core::Ref<WorldRenderState> mWorldState{};
        WaterWorld *mWater{};
        struct InteractorHistory {
            core::float3 mPosition{};
            core::float3 mVelocity{};
            core::f64 mTime{};
        };
        eastl::unordered_map<entt::entity, InteractorHistory> mInteractorHistory{};
        struct WakeSource {
            core::float3 mPosition{};// World position where the interactor passed.
            core::f64 mBirth{};      // Preview time of the drop.
            core::f32 mRadius{};     // Interactor radius, metres.
            core::f32 mStrength{};   // Displaced volume, cubic metres.
        };
        eastl::vector<WakeSource> mWakeSources{};
        // Where each moving interactor last dropped a source.
        eastl::unordered_map<entt::entity, core::float3> mWakeEmitters{};
        struct TextureBindings {
            FGTextureHandle mFoam{};
            FGTextureHandle mNormal{};
        };
        eastl::unordered_map<entt::entity, TextureBindings> mArtBindings{};

        const scene::World *mScene{ nullptr };
        const scene::Camera *mCamera{ nullptr };
        WaterRefractionModule mRefraction;
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_WATER_SIMULATION_MODULE_HH
