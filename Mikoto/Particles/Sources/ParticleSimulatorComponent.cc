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

#include <Particles/ParticleSimulatorComponent.hh>

namespace mikoto::particles {

    ParticleSimulatorComponent::ParticleSimulatorComponent() {
        SetEffect( ParticleEffectHandle::New(
            eastl::vector<ParticleEmitterHandle>{ ParticleEmitterHandle::New() } ) );
    }

    auto ParticleSimulatorComponent::SetEffect( ParticleEffectHandle effect ) -> void {
        eastl::vector<ParticleEmitterInstance> instances{};

        if ( effect ) {
            instances.reserve( effect->GetEmitters().size() );
            for ( const auto &emitter: effect->GetEmitters() ) {
                instances.emplace_back( emitter ).SetSimulationMode( mSimulationMode );
            }
        }

        mEffect = eastl::move( effect );
        mInstances = eastl::move( instances );
    }

    auto ParticleSimulatorComponent::SetEmitter( core::usize index, ParticleEmitterHandle emitter ) -> void {
        auto emitters{ mEffect->GetEmitters() };
        emitters.at( index ) = emitter;
        mEffect = ParticleEffectHandle::New( eastl::move( emitters ) );
        mInstances[index].SetEmitter( eastl::move( emitter ) );
    }

    auto ParticleSimulatorComponent::SetSimulationMode( ParticleSimulationMode mode ) -> void {
        mSimulationMode = mode == ParticleSimulationMode::eGpu ? mode : ParticleSimulationMode::eCpu;
        for ( auto &instance: mInstances ) {
            instance.SetSimulationMode( mSimulationMode );
        }
    }

    auto ParticleSimulatorComponent::GetSimulationMode() const -> ParticleSimulationMode {
        return mSimulationMode;
    }

    auto ParticleSimulatorComponent::Update( core::f32 timeStep, const core::float4x4 &world, core::u64 seed ) -> void {
        for ( auto &instance: mInstances ) {
            instance.Update( timeStep, world, seed++ );
        }
    }

    auto ParticleSimulatorComponent::GetEffect() const -> const ParticleEffectHandle & {
        return mEffect;
    }

    auto ParticleSimulatorComponent::GetInstances() -> eastl::span<ParticleEmitterInstance> {
        return { mInstances.data(), mInstances.size() };
    }

    auto ParticleSimulatorComponent::GetInstances() const -> eastl::span<const ParticleEmitterInstance> {
        return { mInstances.data(), mInstances.size() };
    }
}// namespace mikoto::particles
