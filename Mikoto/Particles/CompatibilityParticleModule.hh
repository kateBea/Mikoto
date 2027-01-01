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

#ifndef MIKOTO_PARTICLES_COMPATIBILITY_PARTICLE_MODULE_HH
#define MIKOTO_PARTICLES_COMPATIBILITY_PARTICLE_MODULE_HH

#include <EASTL/vector.h>

#include <Core/Types.hh>

#include <Renderer/CompatibilityRenderer/CompatibilityFeature.hh>
#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::particles {
    class ParticleEmitterInstance;

    /** One particle as CompatibilityParticle_Vert.slang reads it. */
    struct CompatibilityParticle {
        core::float4 mPositionSize{};
        core::float4 mColor{};
        core::float4 mVelocityRotation{};
        core::float4 mAxisAspect{};
        core::float4 mPivotLook{}; /**< Pivot, the disc's softness, bloom. */
        core::uint4 mPicture{}; /**< Columns, rows, cell, what it shows. */
        core::u32 mFacing{};
        core::u32 mPadding[3]{};
    };

    /**
     * Draws particles in the compatibility renderer, where the processor moves all of them: what ParticleSimulationModule's
     * passes do on the GPU Device is done here before they are uploaded. Their material graphs are left out.
     */
    class CompatibilityParticleModule final : public renderer::ICompatibilityFeature {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Particles" };

        auto Register( renderer::FrameGraph &graph ) -> void override;
        auto DeclareReads( renderer::FGTask &task ) const -> void override;
        auto Prepare( renderer::FrameGraph &graph, const scene::World *world, const scene::Camera *camera ) -> void override;
        auto Draw( renderer::RasterContext &context, const renderer::CompatibilitySceneInputs &scene ) const -> void override;

    private:
        // [Internal types]
        struct Entry {
            CompatibilityParticle mParticle{};
            renderer::rhi::TextureHandle mTexture{};
            core::f32 mDepth{}; // along the view
            bool mIsAdditive{};
        };

        // Particles that follow each other with the same picture.
        struct Batch {
            renderer::rhi::TextureHandle mTexture{};
            core::u32 mFirst{};
            core::u32 mCount{};
            bool mIsAdditive{};
        };

    private:
        // [Internal usage]
        auto Gather( const ParticleEmitterInstance &instance, const core::float4x4 &view ) -> void;
        auto MakeBatches() -> void;

    private:
        eastl::vector<Entry> mEntries{};
        eastl::vector<CompatibilityParticle> mParticles{};
        eastl::vector<Batch> mBatches{};

        // The view plane's axes.
        core::float4 mRight{};
        core::float4 mUp{};

        renderer::FGBufferHandle mBuffer{};
        renderer::FGPipelineHandle mAlphaPipeline{};
        renderer::FGPipelineHandle mAdditivePipeline{};
    };
}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_COMPATIBILITY_PARTICLE_MODULE_HH
