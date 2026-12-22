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

#ifndef MIKOTO_PARTICLES_PARTICLE_SIMULATOR_COMPONENT_HH
#define MIKOTO_PARTICLES_PARTICLE_SIMULATOR_COMPONENT_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Particles/ParticleEffect.hh>
#include <Particles/ParticleEmitter.hh>
#include <Particles/ParticleTypes.hh>

namespace mikoto::particles {

    /** An actor's particle effect: one emitter instance per emitter of the effect, simulated on
     * the CPU by ParticleWorldSystem or on the GPU by the world's ParticleGpuWorld. */
    class ParticleSimulatorComponent {
    public:
        explicit ParticleSimulatorComponent();

        ParticleSimulatorComponent( const ParticleSimulatorComponent &other ) = default;
        ParticleSimulatorComponent( ParticleSimulatorComponent &&other ) noexcept = default;

        auto operator=( const ParticleSimulatorComponent &other ) -> ParticleSimulatorComponent & = default;
        auto operator=( ParticleSimulatorComponent &&other ) noexcept -> ParticleSimulatorComponent & = default;

        auto SetEffect( ParticleEffectHandle effect ) -> void;

        // Switching simulation restarts this component's emitter instances only.
        auto SetSimulationMode( ParticleSimulationMode mode ) -> void;

        auto SetEmitter( core::usize index, ParticleEmitterHandle emitter ) -> void;
        auto Update( core::f32 timeStep, const core::float4x4 &world, core::u64 seed ) -> void;

        MKT_NODISCARD auto GetEffect() const -> const ParticleEffectHandle &;
        MKT_NODISCARD auto GetSimulationMode() const -> ParticleSimulationMode;
        MKT_NODISCARD auto GetInstances() -> eastl::span<ParticleEmitterInstance>;
        MKT_NODISCARD auto GetInstances() const -> eastl::span<const ParticleEmitterInstance>;

    private:
        // GPU by default; the CPU target stays as the fallback.
        ParticleSimulationMode mSimulationMode{ ParticleSimulationMode::eGpu };
        ParticleEffectHandle mEffect{};
        eastl::vector<ParticleEmitterInstance> mInstances{};
    };
}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_PARTICLE_SIMULATOR_COMPONENT_HH
