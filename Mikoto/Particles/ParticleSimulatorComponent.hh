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

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>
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

        /** Switching simulation restarts this component's emitter instances only. */
        auto SetSimulationMode( ParticleSimulationMode mode ) -> void;

        /** Whether the GPU Device can move particles at all. Where it can't, the processor moves every emitter, whatever the mode says. */
        auto SetGpuAvailable( bool isAvailable ) -> void;

        auto SetEmitter( core::usize index, ParticleEmitterHandle emitter ) -> void;
        auto Update( core::f32 timeStep, const core::float4x4 &world, core::u64 seed ) -> void;

        /** The actor whose mesh the mesh location module emits from ( its largest mesh, on it or
         * below it ); 0 for the component's own.
         */
        auto SetMeshSource( core::u64 actor ) -> void;

        /** That mesh this frame; an invalid pose without one. ParticleWorldSystem keeps it current. */
        auto SetMeshPose( ParticleMeshPose pose ) -> void;

        /** Replaces what the effect exposes, keeping its emitters and live particles ( editor ). */
        auto SetUserParameters( eastl::vector<ParticleUserParameter> parameters ) -> void;

        /** Back to the effect's default. */
        auto ResetParameter( eastl::string_view name ) -> void;

        /** This component's own value for one of the effect's user parameters, from the next
         * update. Spawn modules use it for new particles, update modules for live ones too.
         * @return False when the effect has no parameter of this name.
         */
        auto SetParameter( eastl::string_view name, const core::float4 &value ) -> bool;

        /** Names the effect does not have are kept but do nothing, so they return with it. */
        auto SetOverrides( eastl::vector<ParticleParameterOverride> overrides ) -> void;

        MKT_NODISCARD auto UsesMesh() const -> bool;
        MKT_NODISCARD auto GetWaterCrests() const -> const ParticleModule *;
        MKT_NODISCARD auto GetMeshSource() const -> core::u64;
        MKT_NODISCARD auto GetMeshPose() const -> const ParticleMeshPose &;

        MKT_NODISCARD auto GetOverrides() const -> eastl::span<const ParticleParameterOverride>;

        /** The value in use: this component's or the effect's default. Empty for an unknown name. */
        MKT_NODISCARD auto GetParameter( eastl::string_view name ) const -> eastl::optional<core::float4>;

        MKT_NODISCARD auto GetEffect() const -> const ParticleEffectHandle &;
        MKT_NODISCARD auto GetSimulationMode() const -> ParticleSimulationMode;
        MKT_NODISCARD auto GetInstances() -> eastl::span<ParticleEmitterInstance>;
        MKT_NODISCARD auto GetInstances() const -> eastl::span<const ParticleEmitterInstance>;

    private:
        // [Internal usage]

        // Gives the instances the effect's emitters with this component's parameter values.
        auto ApplyParameters() -> void;

        /** Where one of the emitters is simulated. */
        MKT_NODISCARD auto GetEmitterMode( const ParticleEmitterHandle &emitter ) const -> ParticleSimulationMode;
        auto ApplyMode() -> void;

        MKT_NODISCARD auto FindOverride( eastl::string_view name ) const -> const ParticleParameterOverride *;

    private:
        // GPU by default; the CPU target stays as the fallback.
        ParticleSimulationMode mSimulationMode{ ParticleSimulationMode::eGpu };
        bool mIsGpuAvailable{ true };
        ParticleEffectHandle mEffect{};
        eastl::vector<ParticleEmitterInstance> mInstances{};
        eastl::vector<ParticleParameterOverride> mOverrides{};

        core::u64 mMeshSource{};
        ParticleMeshPose mMeshPose{};

        // Several values set in one frame are applied once, by the next update.
        bool mParametersChanged{};
    };
}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_PARTICLE_SIMULATOR_COMPONENT_HH
