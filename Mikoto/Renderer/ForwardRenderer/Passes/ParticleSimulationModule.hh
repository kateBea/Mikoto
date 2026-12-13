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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_PARTICLE_SIMULATION_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_PARTICLE_SIMULATION_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Material/ColorGradient.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/MaterialGraphPayload.hh>
#include <Renderer/Particle/ParticleEmitter.hh>
#include <Renderer/Particle/ParticleGpu.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    class WorldRenderState;

    // Sprite records a view holds at most: one per emitter instance it draws.
    inline constexpr core::u32 kMaxParticleSprites{ 4096 };

    /** What every particle of one emitter instance shares, for one view ( base/Particle.slang ). */
    struct ParticleSpriteRecord {
        core::float4 mTint{ 1.0f };
        core::float4 mAxisAspect{};   // Fixed axis, width over height.
        core::float4 mPivotSoftness{};// Pivot, procedural disc softness, bloom intensity.
        core::uint4 mOptions{};       // Facing, blend, material graph index, flipbook mode.
        core::uint4 mFlipbook{};      // Columns, rows, cycles bits, 0.
        core::uint4 mTextures{ kInvalidParticleTextureIndex };// Descriptors of the GPU texture slots.
        material::ColorGradientSettings mGradient{};
    };

    struct ParticleSimulationInfo {
        FGBufferHandle mRecords{};
        FGBufferHandle mSprites{};
        FGBufferHandle mSlotSprites{};
        FGBufferHandle mAlphaKeys{};
        FGBufferHandle mAdditive{};
        FGBufferHandle mArguments{};
        FGBufferHandle mAppearanceBuffer{};

        // The world's GPU simulation, or this view's placeholders when there is none.
        FGBufferHandle mPool{};
        FGBufferHandle mAliveLists{};
        FGBufferHandle mCounters{};
        FGBufferHandle mCollisionFrame{};
        FGBufferHandle mCollisionDepth{};

        FGPipelineHandle mGatherPipeline{};
        FGPipelineHandle mSortPipeline{};
        FGPipelineHandle mCollisionPipeline{};
        FGPipelineHandle mAlphaPipeline{};
        FGPipelineHandle mAdditivePipeline{};
        FGPipelineHandle mTransparencyPipeline{};// order-independent alpha billboards
        FGPipelineHandle mGridPipeline{};        // the transparency grid's occupancy and splat
        FGSamplerHandle mSampler{};

        // Gather, sort and collision passes are registered ( RegisterPreparation ).
        bool mPrepared{};
    };

    /**
     * A view's part of the particle system. CPU emitters are simulated by the scene's particle
     * system and GPU emitters by the world's GPU simulation ( ParticleGpuWorld ); this module
     * gathers both into billboard records, sorts the alpha ones by depth, draws, and copies
     * its depth for GPU collisions when it is the view that drives them.
     */
    class ParticleSimulationModule final {
    public:
        explicit ParticleSimulationModule( rhi::RenderResolution resolution );

        auto RegisterSimulationPasses( FrameGraph &graph ) -> void;

        /** Gather, sort and collision: once per graph, before the first pass that draws. */
        auto RegisterPreparation( FrameGraph &graph ) -> void;

        /** Alpha billboards in the order-independent transparency grid ( occupancy or splat stage ). */
        auto RegisterTransparency( FrameGraph &graph, core::u32 stage ) -> void;

        /** Sorted: alpha then additive billboards over the scene. Order-independent: alpha
         * billboards into the transparency targets; RegisterAdditivePass draws the rest. */
        auto RegisterRenderPass( FrameGraph &graph ) -> void;

        /** Order-independent only: additive billboards after the transparency resolve. */
        auto RegisterAdditivePass( FrameGraph &graph ) -> void;

        auto SetScene( const scene::World *scene ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;

        /** Adds the world's GPU simulation to the world graph once the scene has a GPU emitter. */
        auto PrepareWorldGraph() -> void;

        /** After the world graph prepared: enables the sort passes this frame's particles need. */
        auto PrepareFrame( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto GetVisibleCount() const -> core::u32;
        MKT_NODISCARD auto GetDroppedCount() const -> core::u32;

    private:
        struct SortPass {
            eastl::string mName{};
            core::u32 mStage{};// The sort size it needs.
        };

        auto RegisterGatherPasses( FrameGraph &graph ) -> void;
        auto RegisterSortPasses( FrameGraph &graph ) -> void;
        auto RegisterCollisionPasses( FrameGraph &graph ) -> void;

        auto DrawBillboards( RasterContext &context, const core::Blackboard &blackboard, FGPipelineHandle pipeline,
            bool alpha, core::u32 stage ) const -> void;
        auto BeginScenePass( RasterContext &context, const core::Blackboard &blackboard ) const -> void;
        auto ImportWorld( FrameGraph &graph, ParticleGpuStorage storage ) -> FGBufferHandle;

        auto GatherParticles( TransferContext &context ) -> void;
        auto AddSprite( TransferContext &context, const ParticleEmitterInstance &instance ) -> core::u32;
        auto GetDescriptor( TransferContext &context, const rhi::TextureHandle &texture ) -> core::u32;
        auto UploadAppearance( TransferContext &context, FGBufferHandle buffer ) -> void;

    private:
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
        const scene::World *mScene{};
        const scene::Camera *mCamera{};
        WorldRenderState *mWorldState{};
        ParticleGpuWorld *mGpuWorld{};

        // CPU particles as raw records, and what each emitter instance shares.
        eastl::vector<ParticleRenderData> mRenderData{};
        eastl::vector<ParticleSpriteRecord> mSprites{};
        eastl::vector<core::u32> mSlotSprites{};// Sprite record per GPU emitter slot.
        eastl::hash_map<const void *, core::u32> mDescriptors{};// This frame's texture descriptors.
        core::u32 mDroppedCount{};

        // One material graph binding per sprite record.
        MaterialGraphPayload mGraphPayload{};
        eastl::vector<material::MaterialGraphBinding> mGraphBindings{};

        // GPU particles this view reads at most ( the world's live bound ), and the sort size.
        core::u32 mGpuThreads{};
        core::u32 mSortSize{ ~0u };
        eastl::vector<SortPass> mSortPasses{};
        bool mPublishCollision{};
        bool mCollisionPassesEnabled{ true };

        // Stand-ins for the world's storages while it has no GPU simulation.
        eastl::array<eastl::shared_ptr<FGSharedBufferStorage>, kParticleGpuStorageCount> mPlaceholders{};
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_PARTICLE_SIMULATION_MODULE_HH
