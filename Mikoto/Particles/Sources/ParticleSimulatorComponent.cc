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

#include <EASTL/algorithm.h>

#include <Particles/ParticleSimulatorComponent.hh>

namespace mikoto::particles {

    ParticleSimulatorComponent::ParticleSimulatorComponent() {
        SetEffect( ParticleEffectHandle::New(
            eastl::vector<ParticleEmitterHandle>{ ParticleEmitterHandle::New() } ) );
    }

    // Only the CPU knows where a water's crests are, so emitters that ask for them run there.
    auto ParticleSimulatorComponent::GetEmitterMode( const ParticleEmitterHandle &emitter ) const -> ParticleSimulationMode {
        const bool needsCpu{ !mIsGpuAvailable || ( emitter && emitter->GetDescription().GetWaterCrests() ) };
        return needsCpu ? ParticleSimulationMode::eCpu : mSimulationMode;
    }

    auto ParticleSimulatorComponent::SetEffect( ParticleEffectHandle effect ) -> void {
        eastl::vector<ParticleEmitterInstance> instances{};

        if ( effect ) {
            instances.reserve( effect->GetEmitters().size() );
            for ( const auto &emitter: effect->ResolveEmitters( GetOverrides() ) ) {
                instances.emplace_back( emitter ).SetSimulationMode( GetEmitterMode( emitter ) );
            }
        }

        mEffect = eastl::move( effect );
        mInstances = eastl::move( instances );
        mParametersChanged = false;
    }

    auto ParticleSimulatorComponent::ApplyParameters() -> void {
        mParametersChanged = false;

        if ( !mEffect ) {
            return;
        }

        auto emitters{ mEffect->ResolveEmitters( GetOverrides() ) };

        for ( core::usize index{}; index < mInstances.size(); ++index ) {
            mInstances[index].SetEmitter( eastl::move( emitters[index] ) );
            mInstances[index].SetSimulationMode( GetEmitterMode( mInstances[index].GetEmitter() ) );
        }
    }

    auto ParticleSimulatorComponent::FindOverride( const eastl::string_view name ) const -> const ParticleParameterOverride * {
        const auto found{ eastl::find_if( mOverrides.begin(), mOverrides.end(), [name]( const ParticleParameterOverride &entry ) { return entry.mName == name; } ) };
        return found != mOverrides.end() ? &*found : nullptr;
    }

    auto ParticleSimulatorComponent::SetUserParameters( eastl::vector<ParticleUserParameter> parameters ) -> void {
        mEffect = ParticleEffectHandle::New( mEffect ? mEffect->GetEmitters() : eastl::vector<ParticleEmitterHandle>{}, eastl::move( parameters ) );
        ApplyParameters();
    }

    auto ParticleSimulatorComponent::SetOverrides( eastl::vector<ParticleParameterOverride> overrides ) -> void {
        mOverrides = eastl::move( overrides );
        mParametersChanged = true;
    }

    auto ParticleSimulatorComponent::SetParameter( const eastl::string_view name, const core::float4 &value ) -> bool {
        const auto *parameter{ mEffect ? mEffect->FindParameter( name ) : nullptr };

        if ( parameter == nullptr ) {
            return false;
        }

        const auto clamped{ parameter->Clamp( value ) };
        auto found{ eastl::find_if( mOverrides.begin(), mOverrides.end(), [name]( const ParticleParameterOverride &entry ) { return entry.mName == name; } ) };

        if ( found == mOverrides.end() ) {
            mOverrides.push_back( { .mName = parameter->mName, .mValue = clamped } );
            mParametersChanged = true;
        }
        else if ( found->mValue != clamped ) {
            found->mValue = clamped;
            mParametersChanged = true;
        }

        return true;
    }

    auto ParticleSimulatorComponent::ResetParameter( const eastl::string_view name ) -> void {
        const auto removed{ eastl::erase_if( mOverrides, [name]( const ParticleParameterOverride &entry ) { return entry.mName == name; } ) };
        mParametersChanged |= removed > 0;
    }

    auto ParticleSimulatorComponent::GetOverrides() const -> eastl::span<const ParticleParameterOverride> {
        return { mOverrides.data(), mOverrides.size() };
    }

    auto ParticleSimulatorComponent::GetParameter( const eastl::string_view name ) const -> eastl::optional<core::float4> {
        const auto *parameter{ mEffect ? mEffect->FindParameter( name ) : nullptr };

        if ( parameter == nullptr ) {
            return {};
        }

        const auto *own{ FindOverride( name ) };
        return own ? parameter->Clamp( own->mValue ) : parameter->mDefault;
    }

    auto ParticleSimulatorComponent::SetEmitter( core::usize index, ParticleEmitterHandle emitter ) -> void {
        auto emitters{ mEffect->GetEmitters() };
        emitters.at( index ) = eastl::move( emitter );
        mEffect = ParticleEffectHandle::New( eastl::move( emitters ), mEffect->GetParameters() );
        ApplyParameters();
    }

    auto ParticleSimulatorComponent::SetMeshSource( const core::u64 actor ) -> void {
        mMeshSource = actor;
    }

    auto ParticleSimulatorComponent::SetMeshPose( ParticleMeshPose pose ) -> void {
        mMeshPose = eastl::move( pose );
    }

    auto ParticleSimulatorComponent::GetWaterCrests() const -> const ParticleModule * {
        for ( const auto &instance: mInstances ) {
            if ( const auto *module{ instance.GetEmitter() ? instance.GetEmitter()->GetDescription().GetWaterCrests() : nullptr } ) {
                return module;
            }
        }

        return nullptr;
    }

    auto ParticleSimulatorComponent::UsesMesh() const -> bool {
        return eastl::any_of( mInstances.begin(), mInstances.end(), []( const ParticleEmitterInstance &instance ) {
            return instance.GetEmitter() && instance.GetEmitter()->GetDescription().UsesMesh();
        } );
    }

    auto ParticleSimulatorComponent::GetMeshSource() const -> core::u64 {
        return mMeshSource;
    }

    auto ParticleSimulatorComponent::GetMeshPose() const -> const ParticleMeshPose & {
        return mMeshPose;
    }

    auto ParticleSimulatorComponent::SetSimulationMode( ParticleSimulationMode mode ) -> void {
        mSimulationMode = mode == ParticleSimulationMode::eGpu ? mode : ParticleSimulationMode::eCpu;
        ApplyMode();
    }

    auto ParticleSimulatorComponent::SetGpuAvailable( const bool isAvailable ) -> void {
        if ( mIsGpuAvailable != isAvailable ) {
            mIsGpuAvailable = isAvailable;
            ApplyMode();
        }
    }

    auto ParticleSimulatorComponent::ApplyMode() -> void {
        for ( auto &instance: mInstances ) {
            instance.SetSimulationMode( GetEmitterMode( instance.GetEmitter() ) );
        }
    }

    auto ParticleSimulatorComponent::GetSimulationMode() const -> ParticleSimulationMode {
        return mSimulationMode;
    }

    auto ParticleSimulatorComponent::Update( core::f32 timeStep, const core::float4x4 &world, core::u64 seed ) -> void {
        if ( mParametersChanged ) {
            ApplyParameters();
        }

        for ( auto &instance: mInstances ) {
            instance.Update( timeStep, world, seed++, &mMeshPose );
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
