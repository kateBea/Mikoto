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

#ifndef MIKOTO_PARTICLES_PARTICLE_SIMULATION_MODULE_HH
#define MIKOTO_PARTICLES_PARTICLE_SIMULATION_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Material/ColorGradient.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/MaterialGraphPayload.hh>
#include <Renderer/Core/ViewFeature.hh>
#include <Particles/ParticleEmitter.hh>
#include <Particles/ParticleGpu.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    class WorldRenderState;
}

namespace mikoto::particles {

    /** Sprite records a view holds at most: one per emitter instance it draws. */
    inline constexpr core::u32 kMaxParticleSprites{ 4096 };

    /** What every particle of one emitter instance shares, for one view ( particles/Particle.slang ). */
    struct ParticleSpriteRecord {
        core::float4 mTint{ 1.0f };

        core::float4 mAxisAspect{};   /**< Fixed axis, width over height. */
        core::float4 mPivotSoftness{}; /**< Pivot, procedural disc softness, bloom intensity. */

        // Options packed for the shader.
        core::uint4 mOptions{};       /**< Facing, blend, material graph index, flipbook mode. */
        core::uint4 mFlipbook{};      /**< Columns, rows, cycles bits, whether drawn after depth of field. */

        core::float4 mSixWay{};      /**< Whether two textures hold light from six sides, brightness of the fire. */

        core::uint4 mTextures{ kInvalidParticleTextureIndex }; /**< Descriptors of the GPU texture slots. */
        material::ColorGradientSettings mGradient{};
    };

    /** What one view needs to draw the particles that the world simulated. */
    struct ParticleSimulationInfo {
        // Billboards gathered this frame.
        renderer::FGBufferHandle mRecords{};
        renderer::FGBufferHandle mSprites{};
        renderer::FGBufferHandle mSlotSprites{};
        renderer::FGBufferHandle mLights{}; /**< light from six sides per record ( ParticleLight_Comp ) */

        // Draw order: alpha by depth, then additive.
        renderer::FGBufferHandle mAlphaKeys{};
        renderer::FGBufferHandle mAdditive{};

        renderer::FGBufferHandle mArguments{};
        renderer::FGBufferHandle mAppearanceBuffer{};

        /** The world's GPU simulation, or this view's placeholders when there is none. */
        renderer::FGBufferHandle mPool{};
        renderer::FGBufferHandle mAliveLists{};
        renderer::FGBufferHandle mCounters{};
        renderer::FGBufferHandle mCollisionFrame{};
        renderer::FGBufferHandle mCollisionDepth{};

        // Compute.
        renderer::FGPipelineHandle mGatherPipeline{};
        renderer::FGPipelineHandle mSortPipeline{};
        renderer::FGPipelineHandle mCollisionPipeline{};
        renderer::FGPipelineHandle mLightPipeline{};

        // Draws.
        renderer::FGPipelineHandle mAlphaPipeline{};
        renderer::FGPipelineHandle mAdditivePipeline{};
        renderer::FGPipelineHandle mTransparencyPipeline{}; /**< order-independent alpha billboards */
        renderer::FGPipelineHandle mGridPipeline{};        /**< the transparency grid's occupancy and splat */

        renderer::FGSamplerHandle mSampler{};

        /** Gather, sort and collision passes are registered ( RegisterPreparation ). */
        bool mPrepared{};
    };

    /**
     * A view's part of the particle system. CPU emitters are simulated by the scene's particle
     * system and GPU emitters by the world's GPU simulation ( ParticleGpuWorld ); this module
     * gathers both into billboard records, sorts the alpha ones by depth, draws, and copies
     * its depth for GPU collisions when it is the view that drives them.
     */
    class ParticleSimulationModule final : public renderer::IViewFeature {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Particles" };

        explicit ParticleSimulationModule( renderer::rhi::RenderResolution resolution );

        /** Adds the world's GPU simulation to the world graph once the scene has a GPU emitter. */
        auto PrepareWorldGraph() -> void override;

        auto SetScene( const scene::World *scene ) -> void override;
        auto SetCamera( const scene::Camera *camera ) -> void override;
        auto SetEnvironmentScale( core::f32 scale ) -> void override;

        /** Sorted: alpha then additive billboards over the scene. Order-independent: alpha
         * billboards into the transparency targets; RegisterAdditivePass draws the rest. */
        auto RegisterRenderPass( renderer::FrameGraph &graph ) -> void;

        /** Gather, sort and collision: once per graph, before the first pass that draws. */
        auto RegisterPreparation( renderer::FrameGraph &graph ) -> void;

        /** Order-independent only: additive billboards after the transparency resolve. */
        auto RegisterAdditivePass( renderer::FrameGraph &graph ) -> void;

        /** Billboards of emitters that stay sharp, over the depth of field's result. */
        auto RegisterAfterDepthOfField( renderer::FrameGraph &graph ) -> void;

        /** After the world graph prepared: counts this frame's particles, which decides the passes that run. */
        auto PrepareFrame( renderer::FrameGraph &graph ) -> void override;

        auto RegisterSimulationPasses( renderer::FrameGraph &graph ) -> void;

        /** Alpha billboards in the order-independent transparency grid ( occupancy or splat stage ). */
        auto RegisterTransparency( renderer::FrameGraph &graph, core::u32 stage ) -> void;

        /** Simulation passes, the transparency grid's billboards, the draw and the additive
         * billboards after the transparency resolve, each at its pipeline stage. */
        auto RegisterPasses( renderer::FrameGraph &graph, renderer::ViewFeatureStage stage, core::u32 transparencyStage ) -> void override;

        MKT_NODISCARD auto GetVisibleCount() const -> core::u32;
        MKT_NODISCARD auto GetDroppedCount() const -> core::u32;

        /** The billboard draws, hidden in the armature-only view. */
        MKT_NODISCARD auto GetSurfacePasses() const -> eastl::span<const core::cstr> override;

    private:
        // [Internal usage]
        auto RegisterSortPasses( renderer::FrameGraph &graph ) -> void;
        auto RegisterGatherPasses( renderer::FrameGraph &graph ) -> void;
        auto RegisterCollisionPasses( renderer::FrameGraph &graph ) -> void;
        auto RegisterLightPass( renderer::FrameGraph &graph ) -> void;

        auto GatherParticles( renderer::TransferContext &context ) -> void;
        auto UploadAppearance( renderer::TransferContext &context, renderer::FGBufferHandle buffer ) -> void;
        auto AddSprite( renderer::TransferContext &context, const ParticleEmitterInstance &instance ) -> core::u32;
        auto GetDescriptor( renderer::TransferContext &context, const renderer::rhi::TextureHandle &texture ) -> core::u32;

        auto ImportWorld( renderer::FrameGraph &graph, ParticleGpuStorage storage ) -> renderer::FGBufferHandle;
        auto BeginScenePass( renderer::RasterContext &context, const core::Blackboard &blackboard, renderer::FGTextureHandle color ) const -> void;
        auto DrawBillboards( renderer::RasterContext &context, const core::Blackboard &blackboard, renderer::FGPipelineHandle pipeline,
            bool alpha, core::u32 stage ) const -> void;

    private:
        renderer::rhi::RenderResolution mResolution{ renderer::rhi::RenderResolution::e1080P };
        const scene::World *mScene{};
        const scene::Camera *mCamera{};
        renderer::WorldRenderState *mWorldState{};
        ParticleGpuWorld *mGpuWorld{};

        // CPU particles as raw records, and what each emitter instance shares.
        eastl::vector<ParticleRenderData> mRenderData{};
        eastl::vector<ParticleSpriteRecord> mSprites{};
        eastl::vector<core::u32> mSlotSprites{};// Sprite record per GPU emitter slot.
        eastl::hash_map<const void *, core::u32> mDescriptors{};// This frame's texture descriptors.
        core::u32 mDroppedCount{};

        // The view has a pass after depth of field, and some emitter draws in it this frame.
        bool mAfterDepthOfField{};
        bool mDrawsAfterDepthOfField{};
        bool mHasSixWayLight{}; // this frame
        core::f32 mEnvironmentScale{};

        // One material graph binding per sprite record.
        renderer::MaterialGraphPayload mGraphPayload{};
        eastl::vector<material::MaterialGraphBinding> mGraphBindings{};

        // GPU particles this view reads at most ( the world's live bound ), and the sort size.
        core::u32 mGpuThreads{};
        core::u32 mSortSize{};
        bool mPublishCollision{};

        // Stand-ins for the world's storages while it has no GPU simulation.
        eastl::array<eastl::shared_ptr<renderer::FGSharedBufferStorage>, kParticleGpuStorageCount> mPlaceholders{};
    };

}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_PARTICLE_SIMULATION_MODULE_HH
