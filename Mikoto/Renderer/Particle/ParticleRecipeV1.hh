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

#ifndef MIKOTO_RENDERER_PARTICLE_PARTICLE_RECIPE_V1_HH
#define MIKOTO_RENDERER_PARTICLE_PARTICLE_RECIPE_V1_HH

#include <yaml-cpp/yaml.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Particle/ParticleEmitter.hh>

namespace mikoto::renderer {

    /**
     * The fixed emitter recipe of particle format version 1. Kept to read old effects and
     * scenes, and as a short way to write presets: ToDescription builds the module stacks
     * that reproduce it.
     */
    struct ParticleRecipeV1 {
        core::u32 mMaxParticles{ 2048 };
        core::u32 mBurstCount{};
        core::u32 mSeed{ 1 };
        core::f32 mEmissionRate{ 100.0f };
        core::f32 mLifetime{ 2.0f };
        core::f32 mLifetimeVariation{ 0.25f };
        core::f32 mSpeed{ 2.0f };
        core::f32 mSpeedVariation{ 0.5f };
        core::f32 mRadius{ 0.15f };
        core::f32 mConeAngle{ 20.0f };
        core::float3 mDirection{ 0.0f, 1.0f, 0.0f };
        core::float3 mAcceleration{ 0.0f, -0.5f, 0.0f };
        core::f32 mDrag{ 0.1f };
        core::f32 mDuration{ 5.0f };
        core::f32 mStartSize{ 0.15f };
        core::f32 mEndSize{ 0.45f };
        core::float4 mStartColor{ 1.0f, 0.45f, 0.08f, 0.8f };
        core::float4 mEndColor{ 0.25f, 0.08f, 0.02f, 0.0f };
        core::f32 mAngularSpeed{ 0.5f };
        core::f32 mSoftness{ 0.8f };
        bool mLooping{ true };

        bool mFadeEnabled{ true };
        core::f32 mFadeIn{ 0.05f };// Fraction of particle lifetime.
        core::f32 mFadeOut{ 0.25f };

        /** Reads a version 1 emitter node; fields it lacks keep their defaults. */
        MKT_NODISCARD static auto Deserialize( const YAML::Node &node ) -> ParticleRecipeV1;

        /** The module stacks that reproduce this recipe. */
        MKT_NODISCARD auto ToDescription() const -> ParticleEmitterDescription;
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_PARTICLE_PARTICLE_RECIPE_V1_HH
