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

#ifndef MIKOTO_PARTICLES_PARTICLE_WORLD_SYSTEM_HH
#define MIKOTO_PARTICLES_PARTICLE_WORLD_SYSTEM_HH

#include <EASTL/shared_ptr.h>

#include <ankerl/unordered_dense.h>

#include <entt/entity/entity.hpp>

#include <Core/Core.hh>

#include <Particles/ParticleMeshSampling.hh>
#include <Particles/ParticleModules.hh>

#include <Scene/WorldSystem.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}

namespace mikoto::particles {

    class ParticleSimulatorComponent;

    /** The actor whose mesh @p simulator, on @p owner, emits from: the one with the most triangles
     * among its mesh source and that actor's descendants; null when there is none.
     */
    MKT_NODISCARD auto FindParticleMesh( const scene::World &world, const scene::Actor &owner, const ParticleSimulatorComponent &simulator ) -> const scene::Actor *;

    /** Advances CPU emitters while playing or simulating. Renderers only read snapshots, so
     * extra views never advance an emitter twice.
     */
    class ParticleWorldSystem final : public scene::WorldSystem {
    public:
        auto Update( scene::WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> scene::WorldPhase override;

    private:
        // [Internal usage]

        // The simulator's mesh as animated and placed this frame.
        MKT_NODISCARD auto MakeMeshPose( const scene::World &world, const scene::Actor &owner, const ParticleSimulatorComponent &simulator, const core::float4x4 &emitter ) -> ParticleMeshPose;

        MKT_NODISCARD auto GetTable( const asset::ModelHandle &model, const asset::MeshNode &mesh ) -> ParticleMeshTableHandle;

    private:
        // Sampling tables in use, one per mesh however many components emit from it. A table keeps
        // its model alive, so a mesh address is not reused while its entry has not expired.
        ankerl::unordered_dense::map<const asset::MeshNode *, eastl::weak_ptr<const ParticleMeshTable>> mTables{};
        ParticleRandom mRandom{};
    };
}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_PARTICLE_WORLD_SYSTEM_HH
