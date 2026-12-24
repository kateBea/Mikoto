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

// =================================================
// Particle system: shared types
//
// The model follows Unreal Engine 5 Niagara: an effect holds emitters, an emitter runs
// four ordered module stacks (emitter spawn, emitter update, particle spawn, particle
// update), and a renderer draws what the simulation leaves in the particle attributes.
// https://dev.epicgames.com/documentation/en-us/unreal-engine/overview-of-niagara-effects-for-unreal-engine
// =================================================

#ifndef MIKOTO_PARTICLES_PARTICLE_TYPES_HH
#define MIKOTO_PARTICLES_PARTICLE_TYPES_HH

#include <type_traits>

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::particles {

    inline constexpr core::u32 kMaxEmitterParticles{ 16384 };
    inline constexpr core::u32 kMaxRenderedParticles{ 65536 };
    inline constexpr core::u32 kInvalidParticleTextureIndex{ 0xffffffffu };

    /** What an emitter is doing. */
    enum class ParticlePlayback {
        ePlaying,
        ePaused,
        eStopped
    };

    /** Where an emitter simulates. */
    enum class ParticleSimulationMode : core::u8 {
        eCpu,
        eGpu
    };

    /** The four module stacks of an emitter, in execution order within a frame. */
    enum class ParticleStage : core::u8 {
        eEmitterSpawn,  /**< Once, when the emitter starts. */
        eEmitterUpdate, /**< Once per simulation step: decides how many particles spawn. */
        eParticleSpawn, /**< Once per new particle: its initial attributes. */
        eParticleUpdate, /**< Every step, for every live particle. */
    };

    inline constexpr core::u32 kParticleStageCount{ 4 };

    /** How the sprite renderer orients a particle's quad. */
    enum class ParticleFacing : core::u32 {
        eCamera,   /**< Faces the camera; the particle rotation spins it in the view plane. */
        eVelocity, /**< Stretched along the velocity on screen, like sparks; rotation is ignored. */
        eFixedAxis, /**< Lies in the plane normal to a fixed world axis, like ground ripples. */
    };

    /** How particles mix with what is behind them. */
    enum class ParticleBlend : core::u32 {
        eAlpha,   /**< Straight alpha over the scene, sorted back to front. */
        eAdditive, /**< Adds light; order does not matter, so it is never sorted. */
    };

    /** Which cell of a sub-UV flipbook a particle shows. */
    enum class ParticleFlipbookMode : core::u32 {
        eByAge, /**< Plays through the cells over the particle's life. */
        eRandom, /**< One random cell per particle, kept for its whole life. */
    };

    /**
     * A curve over normalised particle age ( 0 at birth, 1 at death ), linear between keys.
     * Scalar curves use the first component, colour curves all four. A fixed key count keeps
     * the curve trivially copyable, which the GPU parameter blocks rely on.
     */
    struct ParticleCurve {
        static constexpr core::u32 kMaxKeys{ 8 };

        core::u32 mCount{};
        eastl::array<core::f32, kMaxKeys> mTimes{};
        eastl::array<core::float4, kMaxKeys> mValues{};

        /** Puts keys back in time order and clamps times to [0, 1]. */
        auto Sanitize() -> void;

        auto RemoveKey( core::u32 index ) -> void;

        /** Inserts a key in time order; ignored when the curve is full. */
        auto AddKey( core::f32 time, const core::float4 &value ) -> void;

        MKT_NODISCARD auto Evaluate( core::f32 age ) const -> core::float4;

        /** One key: the curve holds @p value over the whole life. */
        MKT_NODISCARD static auto Constant( const core::float4 &value ) -> ParticleCurve;

        /** Two keys: @p birth at age 0 to @p death at age 1. */
        MKT_NODISCARD static auto Line( const core::float4 &birth, const core::float4 &death ) -> ParticleCurve;

        auto operator==( const ParticleCurve &other ) const -> bool;
    };

    /**
     * One simulated particle. The CPU target keeps every attribute; the GPU target packs only
     * the attributes its modules use. Size and colour are recomputed every step from the base
     * values captured at spawn, so over-life modules never compound.
     */
    struct Particle {
        core::float3 mPosition{};
        core::float3 mVelocity{};
        core::f32 mAge{};
        core::f32 mLifetime{ 1.0f };

        core::f32 mRotation{};
        core::f32 mBaseSize{ 0.1f };
        core::float4 mBaseColor{ 1.0f };

        // Written by the particle update stack every step.
        core::f32 mSize{ 0.1f };
        core::float4 mColor{ 1.0f };

        /** The material texture current at spawn ( ParticleEmitterInstance texture slots ). */
        core::u32 mTextureIndex{ kInvalidParticleTextureIndex };

        /** Uniform in [0, 1), drawn at spawn: picks the cell of a random flipbook. */
        core::f32 mRandom{};

        MKT_NODISCARD auto GetNormalizedAge() const -> core::f32;
    };

    /**
     * One billboard, as the sprite renderer draws it ( particles/Particle.slang ). CPU emitters
     * write it raw; the gather pass finishes it on the GPU for every emitter alike: tint,
     * colour gradient, flipbook cell and the sort key.
     */
    struct ParticleRenderData {
        core::float4 mPositionSize{};   /**< World position, size. */
        core::float4 mColor{};          /**< Straight alpha. */
        core::float4 mVelocityRotation{}; /**< World velocity, rotation in radians. */

        /** Texture descriptor, sprite record, random bits ( raw ) or flipbook cell ( finished ), age bits. */
        core::uint4 mData{ kInvalidParticleTextureIndex, 0, 0, 0 };
    };

}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_PARTICLE_TYPES_HH
