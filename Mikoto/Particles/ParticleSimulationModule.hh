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

#include <FrameGraph/FrameGraph.hh>
#include <Graphics/Core/MeshRenderData.hh>
#include <Graphics/Core/SceneRenderer.hh>
#include <Particles/ParticleEmitter.hh>
#include <Particles/ParticleGpu.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {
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
        graphics::FGBufferHandle mRecords{};
        graphics::FGBufferHandle mSprites{};
        graphics::FGBufferHandle mSlotSprites{};
        graphics::FGBufferHandle mLights{}; /**< light from six sides per record ( ParticleLight_Comp ) */

        // Draw order: alpha by depth, then additive.
        graphics::FGBufferHandle mAlphaKeys{};
        graphics::FGBufferHandle mAdditive{};

        graphics::FGBufferHandle mArguments{};
        graphics::FGBufferHandle mAppearanceBuffer{};

        /** The world's GPU simulation, or this view's placeholders when there is none. */
        graphics::FGBufferHandle mPool{};
        graphics::FGBufferHandle mAliveLists{};
        graphics::FGBufferHandle mCounters{};
        graphics::FGBufferHandle mCollisionFrame{};
        graphics::FGBufferHandle mCollisionDepth{};

        // Compute.
        graphics::FGPipelineHandle mGatherPipeline{};
        graphics::FGPipelineHandle mSortPipeline{};
        graphics::FGPipelineHandle mCollisionPipeline{};
        graphics::FGPipelineHandle mLightPipeline{};

        // Draws.
        graphics::FGPipelineHandle mAlphaPipeline{};
        graphics::FGPipelineHandle mAdditivePipeline{};
        graphics::FGPipelineHandle mTransparencyPipeline{}; /**< order-independent alpha billboards */
        graphics::FGPipelineHandle mGridPipeline{};        /**< the transparency grid's occupancy and splat */

        graphics::FGSamplerHandle mSampler{};

        /** Gather, sort and collision passes are registered ( RegisterPreparation ). */
        bool mPrepared{};
    };

    /**
     * A view's part of the particle system. CPU emitters are simulated by the scene's particle
     * system and GPU emitters by the world's GPU simulation ( ParticleGpuWorld ); this module
     * gathers both into billboard records, sorts the alpha ones by depth, draws, and copies
     * its depth for GPU collisions when it is the view that drives them.
     */
    class ParticleSimulationModule final : public graphics::IViewFeature {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Particles" };

        explicit ParticleSimulationModule( rhi::RenderResolution resolution );

        auto Prepare( const graphics::ViewFrame &frame ) -> void override;

        /** Adds the world's GPU simulation to the world graph once the scene has a GPU emitter. */
        auto PrepareWorldGraph() -> void override;

        /** Sorted: alpha then additive billboards over the scene. Order-independent: alpha
         * billboards into the transparency targets; RegisterAdditivePass draws the rest. */
        auto RegisterRenderPass( graphics::FrameGraph &graph ) -> void;

        /** Gather, sort and collision: once per graph, before the first pass that draws. */
        auto RegisterPreparation( graphics::FrameGraph &graph ) -> void;

        /** Order-independent only: additive billboards after the transparency resolve. */
        auto RegisterAdditivePass( graphics::FrameGraph &graph ) -> void;

        /** Billboards of emitters that stay sharp, over the depth of field's result. */
        auto RegisterAfterDepthOfField( graphics::FrameGraph &graph ) -> void;

        /** After the world graph prepared: counts this frame's particles, which decides the passes that run. */
        auto PrepareFrame( graphics::FrameGraph &graph ) -> void override;

        auto RegisterSimulationPasses( graphics::FrameGraph &graph ) -> void;

        /** Alpha billboards in the order-independent transparency grid ( occupancy or splat stage ). */
        auto RegisterTransparency( graphics::FrameGraph &graph, core::u32 stage ) -> void;

        /** Simulation passes, the transparency grid's billboards, the draw and the additive
         * billboards after the transparency resolve, each at its pipeline stage. */
        auto RegisterPasses( graphics::FrameGraph &graph, graphics::ViewFeatureStage stage, core::u32 transparencyStage ) -> void override;

        MKT_NODISCARD auto GetVisibleCount() const -> core::u32;
        MKT_NODISCARD auto GetDroppedCount() const -> core::u32;

        /** The billboard draws, hidden in the armature-only view. */
        MKT_NODISCARD auto GetSurfacePasses() const -> eastl::span<const core::cstr> override;

    private:
        // [Internal usage]
        auto RegisterSortPasses( graphics::FrameGraph &graph ) -> void;
        auto RegisterGatherPasses( graphics::FrameGraph &graph ) -> void;
        auto RegisterCollisionPasses( graphics::FrameGraph &graph ) -> void;
        auto RegisterLightPass( graphics::FrameGraph &graph ) -> void;

        auto GatherParticles( graphics::TransferContext &context ) -> void;
        auto UploadAppearance( graphics::TransferContext &context, graphics::FGBufferHandle buffer ) -> void;
        auto AddSprite( graphics::TransferContext &context, const ParticleEmitterInstance &instance ) -> core::u32;
        auto GetDescriptor( graphics::TransferContext &context, const rhi::TextureHandle &texture ) -> core::u32;

        auto ImportWorld( graphics::FrameGraph &graph, ParticleGpuStorage storage ) -> graphics::FGBufferHandle;
        auto BeginScenePass( graphics::RasterContext &context, const core::Blackboard &blackboard, graphics::FGTextureHandle color ) const -> void;
        auto DrawBillboards( graphics::RasterContext &context, const core::Blackboard &blackboard, graphics::FGPipelineHandle pipeline,
            bool alpha, core::u32 stage ) const -> void;

    private:
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
        const scene::World *mScene{};
        const scene::Camera *mCamera{};
        graphics::WorldRenderState *mWorldState{};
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
        core::u64 mFrameIndex{};

        // One material graph binding per sprite record.
        graphics::MaterialGraphPayload mGraphPayload{};
        eastl::vector<material::MaterialGraphBinding> mGraphBindings{};

        // GPU particles this view reads at most ( the world's live bound ), and the sort size.
        core::u32 mGpuThreads{};
        core::u32 mSortSize{};
        bool mPublishCollision{};

        // Stand-ins for the world's storages while it has no GPU simulation.
        eastl::array<eastl::shared_ptr<graphics::FGSharedBufferStorage>, kParticleGpuStorageCount> mPlaceholders{};
    };

}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_PARTICLE_SIMULATION_MODULE_HH
