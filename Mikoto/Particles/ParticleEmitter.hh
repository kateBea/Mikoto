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

#ifndef MIKOTO_PARTICLES_PARTICLE_EMITTER_HH
#define MIKOTO_PARTICLES_PARTICLE_EMITTER_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Resource.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Particles/ParticleMaterial.hh>
#include <Particles/ParticleMeshSampling.hh>

#include <Particles/ParticleModules.hh>
#include <Particles/ParticleTypes.hh>

namespace mikoto::particles {

    // References for the simulation and its GPU port:
    // https://alextardif.com/Particles.html
    // https://wickedengine.net/2017/11/gpu-based-particle-simulation/
    // https://github.com/GPUOpen-LibrariesAndSDKs/GPUParticles11/

    /** How the sprite renderer draws an emitter's particles. */
    struct ParticleSpriteSettings {
        ParticleFacing mFacing{ ParticleFacing::eCamera };
        ParticleBlend mBlend{ ParticleBlend::eAlpha };
        bool mAfterDepthOfField{}; /**< Raster: drawn over the picture after depth of field, so it stays sharp. */

        /** Fixed-axis facing: the normal of the quad, in world space. */
        core::float3 mAxis{ 0.0f, 1.0f, 0.0f };

        /** The point of the quad that sits on the particle: ( 0, 0 ) bottom left, ( 0.5, 0.5 ) centre. */
        core::float2 mPivot{ 0.5f, 0.5f };
        core::f32 mAspect{ 1.0f }; /**< Width over height; the particle size is the height. */

        /** Feather of the procedural disc drawn when the material has no texture. */
        core::f32 mSoftness{ 0.8f };

        /** Sub-UV flipbook: the material texture is a grid of cells; 1 x 1 shows the whole texture. */
        core::u32 mFlipbookColumns{ 1 };
        core::u32 mFlipbookRows{ 1 };
        ParticleFlipbookMode mFlipbookMode{ ParticleFlipbookMode::eByAge };
        core::f32 mFlipbookCycles{ 1.0f }; /**< Times the cells play over the life ( by-age mode ). */

        /**
         * The material's first two textures hold smoke lit from six sides, as EmberGen and Houdini write it:
         * ( right, top, back, opacity ) and ( left, bottom, front, fire ), both linear. Sun, lamps and sky then light it.
         */
        bool mSixWayLight{};
        core::f32 mFire{ 4'000.0f }; /**< Nits where the second texture's fire is hottest. */

        MKT_NODISCARD auto GetFlipbookCells() const -> core::u32;

        auto Sanitize() -> void;
        auto Serialize( yaml::Emitter &out ) const -> void;
        auto Deserialize( const yaml::Node &node ) -> void;

        auto operator==( const ParticleSpriteSettings &other ) const -> bool = default;
    };

    /** Everything that defines an emitter: its properties, its four module stacks and its material. */
    struct ParticleEmitterDescription {
        static constexpr core::u32 kFormatVersion{ 2 };

        core::u32 mCapacity{ 2048 }; /**< Live particles at most; spawns beyond it are dropped. */
        core::u32 mSeed{ 1 };
        core::f32 mDuration{ 5.0f }; /**< Seconds of emission per loop, or in total when not looping. */
        bool mLooping{ true };

        ParticleSpriteSettings mSprite{};
        eastl::array<eastl::vector<ParticleModule>, kParticleStageCount> mStacks{};
        particles::ParticleMaterialHandle mMaterial{};

        /**
         * Editor layout of the graph's fixed nodes: the emitter, one head per stage, the sprite
         * renderer ( the module nodes carry their own ).
         */
        static constexpr core::u32 kGraphEmitterNode{ 0 };
        static constexpr core::u32 kGraphFirstStageNode{ 1 };
        static constexpr core::u32 kGraphRendererNode{ kGraphFirstStageNode + kParticleStageCount };
        static constexpr core::u32 kGraphFixedNodes{ kGraphRendererNode + 1 };

        eastl::array<ParticleGraphPosition, kGraphFixedNodes> mGraph{};

        /** Clamps properties and parameters, and drops modules that do not belong to their stack. */
        auto Sanitize() -> void;

        /** Writes the version 2 emitter; the material is written by the effect, as a path. */
        auto Serialize( yaml::Emitter &out ) const -> void;

        /** Whether any module takes a value from the effect's user parameters. */
        MKT_NODISCARD auto HasLinks() const -> bool;

        /** Whether particles are born on the component's mesh. */
        MKT_NODISCARD auto UsesMesh() const -> bool;
        /** The module that asks for a water's crests, or null. */
        MKT_NODISCARD auto GetWaterCrests() const -> const ParticleModule *;

        /** Whether any particle update module needs the GPU ( depth collision ). */
        MKT_NODISCARD auto UsesCollision() const -> bool;

        /** The longest a particle can live, from the particle spawn stack's lifetime module. */
        MKT_NODISCARD auto GetMaxLifetime() const -> core::f32;

        MKT_NODISCARD auto GetStack( ParticleStage stage ) -> eastl::vector<ParticleModule> &;
        MKT_NODISCARD auto GetStack( ParticleStage stage ) const -> const eastl::vector<ParticleModule> &;

        /** The emitter a new effect starts with ( the ParticleEmitterPreset defaults ). */
        MKT_NODISCARD static auto MakeDefault() -> ParticleEmitterDescription;

        MKT_NODISCARD static auto Deserialize( const yaml::Node &node ) -> ParticleEmitterDescription;
    };

    /** An emitter recipe. Immutable: editing creates a new emitter, so instances never see half an edit. */
    class ParticleEmitter final : public core::Resource {
    public:
        explicit ParticleEmitter( ParticleEmitterDescription description = ParticleEmitterDescription::MakeDefault() );

        MKT_NODISCARD auto GetTint() const -> core::float4;
        MKT_NODISCARD auto GetTexture() const -> renderer::rhi::TextureHandle;
        MKT_NODISCARD auto GetDescription() const -> const ParticleEmitterDescription &;
        MKT_NODISCARD auto GetMaterial() const -> const particles::ParticleMaterialHandle &;

        ~ParticleEmitter() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        ParticleEmitterDescription mDescription{};
    };

    using ParticleEmitterHandle = core::Ref<ParticleEmitter>;

    /** What a GPU-target instance asks of the world's GPU simulation since it last asked. */
    struct ParticleGpuWork {
        core::float4x4 mWorld{ 1.0f };
        core::u32 mSteps{};    /**< Fixed steps to integrate the live particles by. */
        core::u32 mSpawns{};   /**< Particles to spawn, after the steps. */
        core::u32 mSpawnBase{}; /**< Particles this instance spawned before: offsets their random streams. */
        core::u32 mTextureSlot{ kInvalidParticleTextureIndex };
    };

    /**
     * One running emitter. Emission ( the emitter stacks, playback, bursts ) always runs here,
     * in fixed steps, so it does not depend on the display frame rate. Particles live here on
     * the CPU target; on the GPU target the instance only queues steps and spawns, which the
     * world's GPU simulation takes once a frame ( ParticleGpuWorld ).
     */
    class ParticleEmitterInstance final {
    public:
        static constexpr core::f64 kFixedStep{ 1.0 / 60.0 };

        /** Catch-up after pauses or debugger stalls is bounded to this many steps. */
        static constexpr core::u32 kMaxCatchUpSteps{ 8 };

        /** GPU particles index their texture through the sprite record, which has this many slots. */
        static constexpr core::u32 kMaxGpuTextureSlots{ 4 };

        explicit ParticleEmitterInstance( ParticleEmitterHandle emitter );

        ParticleEmitterInstance( const ParticleEmitterInstance &other );
        ParticleEmitterInstance( ParticleEmitterInstance && ) noexcept = default;

        auto operator=( const ParticleEmitterInstance &other ) -> ParticleEmitterInstance &;
        auto operator=( ParticleEmitterInstance && ) noexcept -> ParticleEmitterInstance & = default;

        /** Resumes after a pause; starts over after a stop. */
        auto Play() -> void;
        auto Pause() -> void;

        /** Removes all particles and starts over. */
        auto Restart() -> void;

        /** Stops new particles. Without clear, those that exist live on to their end. */
        auto Stop( bool clear = true ) -> void;

        /** The world's origin moved by @p shift: CPU particles and the emitter's last place
         * stay where they were in absolute terms.
         */
        auto ShiftOrigin( const core::float3 &shift ) -> void;

        /** Live particles keep their attributes; the new stacks apply from the next step. */
        auto SetEmitter( ParticleEmitterHandle emitter ) -> void;

        auto SetSimulationMode( ParticleSimulationMode mode ) -> void;

        /** @param mesh The mesh to emit from this frame; null without one. */
        auto Update( core::f32 timeStep, const core::float4x4 &world, core::u64 entitySeed, const ParticleMeshPose *mesh = nullptr ) -> void;

        MKT_NODISCARD auto IsEmitting() const -> bool;
        MKT_NODISCARD auto GetID() const -> core::u64;
        MKT_NODISCARD auto GetSimulationTick() const -> core::u64;
        MKT_NODISCARD auto GetRestartRevision() const -> core::u64;
        MKT_NODISCARD auto GetSimulationMode() const -> ParticleSimulationMode;

        MKT_NODISCARD auto GetAppliedSeed() const -> core::u32;
        MKT_NODISCARD auto GetTextureSlotCount() const -> core::u32;

        /** Statistics: particles spawned since the last restart ( requested, on the GPU target ). */
        MKT_NODISCARD auto GetSpawnedParticles() const -> core::u64;

        /** Statistics: the CPU time of the last update. */
        MKT_NODISCARD auto GetUpdateMilliseconds() const -> core::f32;

        MKT_NODISCARD auto GetEmitter() const -> const ParticleEmitterHandle &;
        MKT_NODISCARD auto GetParticles() const -> const eastl::vector<Particle> &;
        MKT_NODISCARD auto GetParticleTexture( core::u32 index ) const -> renderer::rhi::TextureHandle;

        /** Hands the queued GPU work over and clears it; called once a frame by the world's GPU simulation. */
        MKT_NODISCARD auto TakeGpuWork() const -> ParticleGpuWork;

        MKT_NODISCARD auto GetPlayback() const -> ParticlePlayback;
        MKT_NODISCARD auto GetDroppedParticles() const -> core::u64;

    private:
        // [Internal types]
        struct TextureSlot {
            renderer::rhi::TextureHandle mTexture{};
            core::u32 mLiveCount{};// CPU target.

            // GPU target: particle counts stay on the GPU, so a slot frees once the last
            // particle that could use it has surely died.
            core::f32 mReleaseTime{};
        };

        // When emission stopped early ( Stop without clearing ); the GPU target drains from here.
        static constexpr core::f32 kNeverEnds{ 3.4e38f };

    private:
        // [Internal usage]
        auto BindSpawnTexture() -> void;
        auto Spawn( const core::float4x4 &world, core::u32 count, const ParticleMeshPose *mesh ) -> void;

        auto Emit( const core::float4x4 &world, core::u32 count, const ParticleMeshPose *mesh ) -> void;
        auto Step( core::f32 timeStep, const core::float4x4 &world, const ParticleMeshPose *mesh ) -> void;

        auto UpdateParticle( Particle &particle, core::f32 timeStep ) const -> void;

        MKT_NODISCARD auto IsGpu() const -> bool;
        MKT_NODISCARD auto CountSpawns( core::f32 timeStep, core::f32 emissionTime, core::f32 distance ) -> core::u32;

        MKT_NODISCARD static auto AllocateID() -> core::u64;

    private:
        eastl::vector<Particle> mParticles{};
        eastl::vector<TextureSlot> mTextureSlots{};
        core::u32 mSpawnTextureIndex{ kInvalidParticleTextureIndex };

        core::u64 mID{ AllocateID() };
        ParticleEmitterHandle mEmitter{};
        ParticlePlayback mPlayback{ ParticlePlayback::ePlaying };

        // Random stream.
        ParticleRandom mRandom{};
        core::u32 mAppliedSeed{};

        // Statistics.
        core::u64 mDroppedParticles{};
        core::u64 mSpawnedParticles{};
        core::f32 mUpdateMilliseconds{};

        // Fixed steps: time not simulated yet, and time emitting.
        core::f64 mTimeAccumulator{};
        core::f32 mElapsed{};

        core::f32 mEmissionEnd{ kNeverEnds };

        // Mutable: the world's GPU simulation consumes it through the scene's const registry.
        mutable ParticleGpuWork mGpuWork{};
        mutable core::u32 mGpuSpawned{};

        // Fractional spawns carried between steps, one per emitter update module.
        eastl::vector<core::f64> mSpawnRemainders{};

        // Where the emitter was at the previous step, for spawn per distance.
        core::float3 mPreviousOrigin{};

        core::u64 mSimulationTick{};
        core::u64 mRestartRevision{ 1 };

        ParticleSimulationMode mSimulationMode{ ParticleSimulationMode::eCpu };

        bool mStarted{};
        bool mEmitting{ true };
    };

}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_PARTICLE_EMITTER_HH
