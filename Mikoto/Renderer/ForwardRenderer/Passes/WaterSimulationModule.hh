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

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    // https://alextardif.com/Water.html
    // https://alextardif.com/Water.html
    // https://keobkeig.dev/tutorials/realistic-water-tutorial

    class WorldRenderState;

    struct WaterFftPatch {
        entt::entity mEntity{ entt::null };
        scene::WaterSimulationComponent::FftSettings mSettings{};
        WaterSpectrumBand mBand{};
        core::f64 mTime{};

        auto operator==( const WaterFftPatch & ) const -> bool = default;
    };

    /** World-owned FFT allocations. View-dependent coast/history stay in the module. */
    struct WorldWaterData {
        explicit WorldWaterData();
        /** Tests water identity/settings/time against the last submitted FFT snapshot.
         * @param patches Ordered water/cascade inputs prepared by a world view.
         * @return True when a nonempty snapshot needs GPU evaluation.
         */
        MKT_NODISCARD auto IsFftUpdateRequired( const eastl::vector<WaterFftPatch> &patches ) const -> bool;

        eastl::shared_ptr<FGSharedBufferStorage> mInitial{};
        eastl::shared_ptr<FGSharedBufferStorage> mSpectrum{};
        eastl::shared_ptr<FGSharedBufferStorage> mRows{};
        eastl::shared_ptr<FGSharedBufferStorage> mDisplacement{};
        eastl::shared_ptr<FGSharedBufferStorage> mPrevious{};
        eastl::shared_ptr<FGSharedBufferStorage> mGradients{};
        eastl::vector<WaterFftPatch> mCompletedPatches{};
        eastl::vector<WaterFftPatch> mUploadedSpectra{};
        bool mHasCompletedFft{};
    };

    struct WaterSimulationModuleInfo {
        FGBufferHandle mVertices{};
        FGBufferHandle mIndices{};
        FGBufferHandle mWaves{};
        FGBufferHandle mSurfaces{};
        FGBufferHandle mCoast{};
        FGBufferHandle mCoastHistory{};
        FGBufferHandle mCoastScratch{};
        FGBufferHandle mInteractors{};
        FGBufferHandle mFftInitialSpectrum{};
        FGBufferHandle mFftSpectrum{};
        FGBufferHandle mFftRows{};
        FGBufferHandle mFftDisplacement{};
        FGBufferHandle mFftPrevious{};
        FGBufferHandle mFftGradients{};
        FGPipelineHandle mFftTransformPipeline{};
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
        /** Sizes shared FFT storage without recording GPU commands. */
        auto PrepareWorld( FGResourcePreparationContext &context, core::Blackboard &blackboard ) -> void;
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

        auto RegisterFftSpectrumPass( FrameGraph &graph ) -> void;
        auto RegisterFftRowsPass( FrameGraph &graph ) -> void;
        auto RegisterFftColumnsPass( FrameGraph &graph ) -> void;
        auto RegisterFftTransformPass( FrameGraph &graph, core::cstr name, FGPipelineHandle pipeline,
            FGBufferHandle input, FGBufferHandle output, bool columns ) -> void;
        auto RegisterFftGradientsPass( FrameGraph &graph ) -> void;
        auto RegisterFftMipPasses( FrameGraph &graph ) -> void;
        MKT_NODISCARD auto GetFftInverseDelta( core::usize index ) const -> core::f32;
        auto PrepareFftInputs( TransferContext &ctx, const WaterSimulationModuleInfo &info ) -> void;

        /** The FFT settings to simulate: the authored ones, with wind from the world when asked. */
        MKT_NODISCARD auto ResolveFftSettings( entt::entity entity, const scene::WaterSimulationComponent &simulation ) const
            -> scene::WaterSimulationComponent::FftSettings;

    public:
        // One simulated water plane; its index is its record in WaterSimulationModuleInfo::mSurfaces.
        struct Plane {
            entt::entity mEntity{ entt::null };
            core::RevisionTracked::Revision mRevision{};
            core::u32 mFirstVertex{};
            core::u32 mFirstIndex{};
            core::u32 mIndexCount{};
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
        eastl::vector<WaterFftPatch> mFftPatches{};
        core::Ref<WorldRenderState> mWorldState{};
        WorldWaterData *mShared{};
        struct InteractorHistory {
            core::float3 mPosition{};
            core::float3 mVelocity{};
            core::f64 mTime{};
        };
        eastl::unordered_map<entt::entity, InteractorHistory> mInteractorHistory{};
        struct TextureBindings {
            FGTextureHandle mFoam{};
            FGTextureHandle mNormal{};
        };
        eastl::unordered_map<entt::entity, TextureBindings> mArtBindings{};
        bool mFftHistoryValid{};
        bool mSimulateFft{};
        bool mFftRecorded{};

        const scene::World *mScene{ nullptr };
        const scene::Camera *mCamera{ nullptr };
        WaterRefractionModule mRefraction;
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_WATER_SIMULATION_MODULE_HH
