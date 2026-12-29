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

#include <atomic>
#include <chrono>
#include <cmath>
#include <string>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Particles/ParticleEmitter.hh>
#include <Particles/ParticleEmitterPreset.hh>

namespace mikoto::particles {

    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr f32 kMinDuration{ 0.02f };
    static constexpr f32 kMaxDuration{ 3600.0f };
    static constexpr f32 kMinSoftness{ 0.01f };
    static constexpr f32 kMaxSoftness{ 1.0f };
    static constexpr f32 kMinAspect{ 0.01f };
    static constexpr f32 kMaxAspect{ 100.0f };
    static constexpr u32 kMaxFlipbookCells{ 64 };// Per side.
    static constexpr f32 kMinFlipbookCycles{ 0.01f };
    static constexpr f32 kMaxFlipbookCycles{ 100.0f };
    static constexpr f32 kMinimumAxisLength{ 0.0001f };

    static constexpr core::cstr kFacingKeys[]{ "camera", "velocity", "fixed_axis" };
    static constexpr core::cstr kBlendKeys[]{ "alpha", "additive" };
    static constexpr core::cstr kFlipbookModeKeys[]{ "by_age", "random" };

    // Enumerations are written by key, so reordering them never breaks files.
    template<typename Enum, usize Count>
    static auto WriteKey( yaml::Emitter &out, core::cstr name, Enum value, const core::cstr ( &keys )[Count] ) -> void {
        out << yaml::kKey << name << yaml::kValue << keys[eastl::min( static_cast<usize>( value ), Count - 1 )];
    }

    template<typename Enum, usize Count>
    static auto ReadKey( const yaml::Node &node, core::cstr name, Enum &value, const core::cstr ( &keys )[Count] ) -> void {
        const auto field{ node[name] };

        if ( !field ) {
            return;
        }

        const auto key{ field.as<std::string>() };

        for ( usize index{}; index < Count; ++index ) {
            if ( key == keys[index] ) {
                value = static_cast<Enum>( index );
                return;
            }
        }

        MKT_THROW_RUNTIME_ERROR( string::Format( "Unknown particle sprite {} '{}'.", name, key.c_str() ).c_str() );
    }

    // =================================================
    // Sprite settings
    // =================================================

    auto ParticleSpriteSettings::GetFlipbookCells() const -> u32 {
        return mFlipbookColumns * mFlipbookRows;
    }

    auto ParticleSpriteSettings::Sanitize() -> void {
        const auto length{ glm::length( mAxis ) };
        mAxis = length > kMinimumAxisLength ? mAxis / length : float3{ 0.0f, 1.0f, 0.0f };
        mPivot = glm::clamp( mPivot, float2{ 0.0f }, float2{ 1.0f } );
        mFire = eastl::max( mFire, 0.0f );
        mAspect = eastl::clamp( mAspect, kMinAspect, kMaxAspect );
        mSoftness = eastl::clamp( mSoftness, kMinSoftness, kMaxSoftness );
        mFlipbookColumns = eastl::clamp( mFlipbookColumns, 1u, kMaxFlipbookCells );
        mFlipbookRows = eastl::clamp( mFlipbookRows, 1u, kMaxFlipbookCells );
        mFlipbookCycles = eastl::clamp( mFlipbookCycles, kMinFlipbookCycles, kMaxFlipbookCycles );
    }

    auto ParticleSpriteSettings::Serialize( yaml::Emitter &out ) const -> void {
        out << yaml::kBeginMap;
        WriteKey( out, "Facing", mFacing, kFacingKeys );
        WriteKey( out, "Blend", mBlend, kBlendKeys );
        out << yaml::kKey << "AfterDepthOfField" << yaml::kValue << mAfterDepthOfField;
        out << yaml::kKey << "SixWayLight" << yaml::kValue << mSixWayLight;
        out << yaml::kKey << "Fire" << yaml::kValue << mFire;
        out << yaml::kKey << "Axis" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << mAxis.x << mAxis.y << mAxis.z << yaml::kEndSequence;
        out << yaml::kKey << "Pivot" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << mPivot.x << mPivot.y << yaml::kEndSequence;
        out << yaml::kKey << "Aspect" << yaml::kValue << mAspect;
        out << yaml::kKey << "Softness" << yaml::kValue << mSoftness;

        out << yaml::kKey << "Flipbook" << yaml::kValue << yaml::kBeginMap;
        out << yaml::kKey << "Columns" << yaml::kValue << mFlipbookColumns;
        out << yaml::kKey << "Rows" << yaml::kValue << mFlipbookRows;
        WriteKey( out, "Mode", mFlipbookMode, kFlipbookModeKeys );
        out << yaml::kKey << "Cycles" << yaml::kValue << mFlipbookCycles;
        out << yaml::kEndMap;

        out << yaml::kEndMap;
    }

    auto ParticleSpriteSettings::Deserialize( const yaml::Node &node ) -> void {
        if ( !node.IsMap() ) {
            MKT_THROW_RUNTIME_ERROR( "Particle sprite settings must be a map." );
        }

        ReadKey( node, "Facing", mFacing, kFacingKeys );
        ReadKey( node, "Blend", mBlend, kBlendKeys );
        mAfterDepthOfField = node["AfterDepthOfField"].as<bool>( mAfterDepthOfField );
        mSixWayLight = node["SixWayLight"].as<bool>( mSixWayLight );
        mFire = node["Fire"].as<f32>( mFire );

        if ( const auto axis{ node["Axis"] }; axis && axis.IsSequence() && axis.size() == 3 ) {
            mAxis = float3{ axis[0].as<f32>(), axis[1].as<f32>(), axis[2].as<f32>() };
        }

        if ( const auto pivot{ node["Pivot"] }; pivot && pivot.IsSequence() && pivot.size() == 2 ) {
            mPivot = float2{ pivot[0].as<f32>(), pivot[1].as<f32>() };
        }

        mAspect = node["Aspect"].as<f32>( mAspect );
        mSoftness = node["Softness"].as<f32>( mSoftness );

        if ( const auto flipbook{ node["Flipbook"] } ) {
            mFlipbookColumns = flipbook["Columns"].as<u32>( mFlipbookColumns );
            mFlipbookRows = flipbook["Rows"].as<u32>( mFlipbookRows );
            ReadKey( flipbook, "Mode", mFlipbookMode, kFlipbookModeKeys );
            mFlipbookCycles = flipbook["Cycles"].as<f32>( mFlipbookCycles );
        }

        Sanitize();
    }

    // =================================================
    // Description
    // =================================================

    auto ParticleEmitterDescription::MakeDefault() -> ParticleEmitterDescription {
        return ParticleEmitterPreset{}.ToDescription();
    }

    auto ParticleEmitterDescription::GetStack( ParticleStage stage ) -> eastl::vector<ParticleModule> & {
        return mStacks[static_cast<usize>( stage )];
    }

    auto ParticleEmitterDescription::GetStack( ParticleStage stage ) const -> const eastl::vector<ParticleModule> & {
        return mStacks[static_cast<usize>( stage )];
    }

    auto ParticleEmitterDescription::Sanitize() -> void {
        mCapacity = eastl::clamp( mCapacity, 1u, kMaxEmitterParticles );
        mDuration = eastl::clamp( mDuration, kMinDuration, kMaxDuration );
        mSprite.Sanitize();

        for ( u32 index{}; index < kParticleStageCount; ++index ) {
            const auto stage{ static_cast<ParticleStage>( index ) };
            auto &stack{ mStacks[index] };

            eastl::erase_if( stack, [stage]( const ParticleModule &module ) {
                return !module.GetDescriptor().AllowsStage( stage );
            } );

            for ( auto &module: stack ) {
                module.Sanitize();
            }
        }
    }

    auto ParticleEmitterDescription::GetMaxLifetime() const -> f32 {
        // A particle without a lifetime module keeps the default.
        auto lifetime{ Particle{}.mLifetime };

        for ( const auto &module: GetStack( ParticleStage::eParticleSpawn ) ) {
            if ( module.mEnabled && module.mType == ParticleModuleType::eInitialLifetime ) {
                using P = InitialLifetimeParameters;
                lifetime = module.GetFloat( P::kLifetime ) * ( 1.0f + module.GetFloat( P::kVariation ) );
            }
        }

        return lifetime;
    }

    auto ParticleEmitterDescription::HasLinks() const -> bool {
        return eastl::any_of( mStacks.begin(), mStacks.end(), []( const auto &stack ) {
            return eastl::any_of( stack.begin(), stack.end(), []( const ParticleModule &module ) { return module.HasLinks(); } );
        } );
    }

    auto ParticleEmitterDescription::UsesMesh() const -> bool {
        const auto &stack{ GetStack( ParticleStage::eParticleSpawn ) };

        return eastl::any_of( stack.begin(), stack.end(), []( const ParticleModule &module ) {
            return module.mEnabled && module.mType == ParticleModuleType::eMeshLocation;
        } );
    }

    auto ParticleEmitterDescription::GetWaterCrests() const -> const ParticleModule * {
        const auto &stack{ GetStack( ParticleStage::eParticleSpawn ) };
        const auto found{ eastl::find_if( stack.begin(), stack.end(), []( const ParticleModule &module ) {
            return module.mEnabled && module.mType == ParticleModuleType::eWaterCrests;
        } ) };

        return found != stack.end() ? &*found : nullptr;
    }

    auto ParticleEmitterDescription::UsesCollision() const -> bool {
        const auto &stack{ GetStack( ParticleStage::eParticleUpdate ) };

        return eastl::any_of( stack.begin(), stack.end(), []( const ParticleModule &module ) {
            return module.mEnabled && module.mType == ParticleModuleType::eCollision;
        } );
    }

    auto ParticleEmitterDescription::Serialize( yaml::Emitter &out ) const -> void {
        auto copy{ *this };
        copy.Sanitize();

        out << yaml::kBeginMap;
        out << yaml::kKey << "Version" << yaml::kValue << kFormatVersion;
        out << yaml::kKey << "Capacity" << yaml::kValue << copy.mCapacity;
        out << yaml::kKey << "Seed" << yaml::kValue << copy.mSeed;
        out << yaml::kKey << "Duration" << yaml::kValue << copy.mDuration;
        out << yaml::kKey << "Looping" << yaml::kValue << copy.mLooping;

        out << yaml::kKey << "Sprite" << yaml::kValue;
        copy.mSprite.Serialize( out );

        out << yaml::kKey << "Stacks" << yaml::kValue << yaml::kBeginMap;

        for ( u32 index{}; index < kParticleStageCount; ++index ) {
            out << yaml::kKey << GetParticleStageKey( static_cast<ParticleStage>( index ) ) << yaml::kValue << yaml::kBeginSequence;

            for ( const auto &module: copy.mStacks[index] ) {
                module.Serialize( out );
            }

            out << yaml::kEndSequence;
        }

        out << yaml::kEndMap;

        out << yaml::kKey << "Graph" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &position: copy.mGraph ) {
            position.Serialize( out );
        }

        out << yaml::kEndSequence;
        out << yaml::kEndMap;
    }

    auto ParticleEmitterDescription::Deserialize( const yaml::Node &node ) -> ParticleEmitterDescription {
        if ( !node.IsMap() || node["Version"].as<u32>( 0 ) != kFormatVersion ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported particle emitter version." );
        }

        ParticleEmitterDescription description{};
        description.mCapacity = node["Capacity"].as<u32>( description.mCapacity );
        description.mSeed = node["Seed"].as<u32>( description.mSeed );
        description.mDuration = node["Duration"].as<f32>( description.mDuration );
        description.mLooping = node["Looping"].as<bool>( description.mLooping );

        if ( const auto sprite{ node["Sprite"] } ) {
            description.mSprite.Deserialize( sprite );
        }

        // Editor layout only: a missing or malformed entry leaves its node to the editor's layout.
        if ( const auto graph{ node["Graph"] }; graph && graph.IsSequence() ) {
            for ( u32 index{}; index < eastl::min<u32>( static_cast<u32>( graph.size() ), kGraphFixedNodes ); ++index ) {
                description.mGraph[index] = ParticleGraphPosition::Deserialize( graph[index] );
            }
        }

        if ( const auto stacks{ node["Stacks"] } ) {
            if ( !stacks.IsMap() ) {
                MKT_THROW_RUNTIME_ERROR( "Particle emitter stacks must be a map." );
            }

            for ( u32 index{}; index < kParticleStageCount; ++index ) {
                const auto stage{ static_cast<ParticleStage>( index ) };
                const auto modules{ stacks[GetParticleStageKey( stage )] };

                if ( !modules ) {
                    continue;
                }

                if ( !modules.IsSequence() ) {
                    MKT_THROW_RUNTIME_ERROR( "A particle stack must be a list of modules." );
                }

                for ( const auto &entry: modules ) {
                    auto module{ ParticleModule::Deserialize( entry ) };

                    if ( !module.GetDescriptor().AllowsStage( stage ) ) {
                        MKT_THROW_RUNTIME_ERROR( string::Format( "Particle module '{}' cannot sit in the {} stack.",
                            module.GetDescriptor().mKey, GetParticleStageKey( stage ) ).c_str() );
                    }

                    description.mStacks[index].push_back( eastl::move( module ) );
                }
            }
        }

        description.Sanitize();
        return description;
    }

    // =================================================
    // Emitter
    // =================================================

    ParticleEmitter::ParticleEmitter( ParticleEmitterDescription description )
        : mDescription{ eastl::move( description ) } {
        mDescription.Sanitize();
        Initialize();
    }

    ParticleEmitter::~ParticleEmitter() {
        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto ParticleEmitter::Initialize() -> void {
        mIsAllocated = true;
    }

    auto ParticleEmitter::Destroy() -> void {
        mIsAllocated = false;
    }

    auto ParticleEmitter::GetDescription() const -> const ParticleEmitterDescription & {
        return mDescription;
    }

    auto ParticleEmitter::GetMaterial() const -> const particles::ParticleMaterialHandle & {
        return mDescription.mMaterial;
    }

    auto ParticleEmitter::GetTint() const -> float4 {
        return mDescription.mMaterial ? mDescription.mMaterial->GetColor() : float4{ 1.0f };
    }

    auto ParticleEmitter::GetTexture() const -> rhi::TextureHandle {
        return mDescription.mMaterial ? mDescription.mMaterial->GetTexture() : rhi::TextureHandle{};
    }

    // =================================================
    // Instance
    // =================================================

    auto ParticleEmitterInstance::AllocateID() -> u64 {
        static std::atomic<u64> next{ 1 };
        return next.fetch_add( 1, std::memory_order_relaxed );
    }

    ParticleEmitterInstance::ParticleEmitterInstance( ParticleEmitterHandle emitter )
        : mEmitter{ eastl::move( emitter ) } {
    }

    // A copy is a fresh instance of the same emitter, never a second owner of live particles.
    ParticleEmitterInstance::ParticleEmitterInstance( const ParticleEmitterInstance &other )
        : mEmitter{ other.mEmitter }, mSimulationMode{ other.mSimulationMode } {
    }

    auto ParticleEmitterInstance::operator=( const ParticleEmitterInstance &other ) -> ParticleEmitterInstance & {
        if ( this != &other ) {
            mEmitter = other.mEmitter;
            mSimulationMode = other.mSimulationMode;
            Restart();
        }

        return *this;
    }

    auto ParticleEmitterInstance::GetID() const -> u64 {
        return mID;
    }

    auto ParticleEmitterInstance::GetEmitter() const -> const ParticleEmitterHandle & {
        return mEmitter;
    }

    auto ParticleEmitterInstance::SetEmitter( ParticleEmitterHandle emitter ) -> void {
        mEmitter = eastl::move( emitter );
    }

    auto ParticleEmitterInstance::GetParticles() const -> const eastl::vector<Particle> & {
        return mParticles;
    }

    auto ParticleEmitterInstance::GetParticleTexture( u32 index ) const -> rhi::TextureHandle {
        return index < mTextureSlots.size() ? mTextureSlots[index].mTexture : rhi::TextureHandle{};
    }

    auto ParticleEmitterInstance::GetTextureSlotCount() const -> u32 {
        return as<u32>( mTextureSlots.size() );
    }

    auto ParticleEmitterInstance::GetAppliedSeed() const -> u32 {
        return mAppliedSeed;
    }

    auto ParticleEmitterInstance::IsGpu() const -> bool {
        return mSimulationMode == ParticleSimulationMode::eGpu;
    }

    auto ParticleEmitterInstance::TakeGpuWork() const -> ParticleGpuWork {
        auto work{ mGpuWork };
        work.mSpawnBase = mGpuSpawned;
        mGpuSpawned += work.mSpawns;

        // The transform stays: an emitter that does not move keeps spawning in place.
        mGpuWork.mSteps = 0;
        mGpuWork.mSpawns = 0;
        return work;
    }

    auto ParticleEmitterInstance::GetPlayback() const -> ParticlePlayback {
        return mPlayback;
    }

    auto ParticleEmitterInstance::GetDroppedParticles() const -> u64 {
        return mDroppedParticles;
    }

    auto ParticleEmitterInstance::GetSpawnedParticles() const -> u64 {
        return mSpawnedParticles;
    }

    auto ParticleEmitterInstance::GetUpdateMilliseconds() const -> f32 {
        return mUpdateMilliseconds;
    }

    auto ParticleEmitterInstance::GetSimulationMode() const -> ParticleSimulationMode {
        return mSimulationMode;
    }

    auto ParticleEmitterInstance::GetSimulationTick() const -> u64 {
        return mSimulationTick;
    }

    auto ParticleEmitterInstance::GetRestartRevision() const -> u64 {
        return mRestartRevision;
    }

    auto ParticleEmitterInstance::ShiftOrigin( const core::float3 &shift ) -> void {
        for ( auto &particle: mParticles ) {
            particle.mPosition -= shift;
        }

        mPreviousOrigin -= shift;
    }

    auto ParticleEmitterInstance::IsEmitting() const -> bool {
        return mEmitting;
    }

    auto ParticleEmitterInstance::Play() -> void {
        if ( mPlayback == ParticlePlayback::eStopped ) {
            Restart();
        }
        else {
            // Resuming a paused, draining emitter must not restart emission.
            mPlayback = ParticlePlayback::ePlaying;
        }
    }

    auto ParticleEmitterInstance::Pause() -> void {
        mPlayback = ParticlePlayback::ePaused;
    }

    auto ParticleEmitterInstance::Stop( bool clear ) -> void {
        if ( mEmitting ) {
            mEmissionEnd = mElapsed;
        }

        mEmitting = false;

        // A draining emitter keeps integrating its particles but spawns no new ones.
        mPlayback = clear ? ParticlePlayback::eStopped : ParticlePlayback::ePlaying;

        if ( clear ) {
            mParticles.clear();
            mTextureSlots.clear();
            mTimeAccumulator = 0;
            mSimulationTick = 0;
            ++mRestartRevision;
        }
    }

    auto ParticleEmitterInstance::Restart() -> void {
        ++mRestartRevision;
        mSimulationTick = 0;
        mParticles.clear();
        mTextureSlots.clear();
        mSpawnRemainders.clear();
        mPlayback = ParticlePlayback::ePlaying;
        mTimeAccumulator = 0;
        mElapsed = 0;
        mEmissionEnd = kNeverEnds;
        mDroppedParticles = 0;
        mSpawnedParticles = 0;
        mGpuWork = {};
        mGpuSpawned = 0;
        mStarted = false;
        mEmitting = true;
    }

    auto ParticleEmitterInstance::SetSimulationMode( ParticleSimulationMode mode ) -> void {
        if ( mSimulationMode == mode ) {
            return;
        }

        // Switching targets restarts the emitter but keeps whether it plays and emits.
        const auto playback{ mPlayback };
        const bool emitting{ mEmitting };

        mSimulationMode = mode;
        Restart();

        mPlayback = playback;
        mEmitting = emitting;
    }

    auto ParticleEmitterInstance::BindSpawnTexture() -> void {
        // Particles keep the texture current at their birth; a slot is reused once nothing shows it.
        const auto texture{ mEmitter->GetTexture() };

        mSpawnTextureIndex = kInvalidParticleTextureIndex;
        u32 available{ kInvalidParticleTextureIndex };
        u32 oldest{};

        for ( u32 index{}; index < mTextureSlots.size(); ++index ) {
            auto &slot{ mTextureSlots[index] };
            const bool unused{ IsGpu() ? mElapsed >= slot.mReleaseTime : slot.mLiveCount == 0 };

            if ( texture && slot.mTexture == texture ) {
                mSpawnTextureIndex = index;
            }
            else if ( unused ) {
                slot.mTexture.Reset();
                available = index;
            }

            if ( slot.mReleaseTime < mTextureSlots[oldest].mReleaseTime ) {
                oldest = index;
            }
        }

        if ( texture && mSpawnTextureIndex == kInvalidParticleTextureIndex ) {
            const bool full{ IsGpu() && mTextureSlots.size() == kMaxGpuTextureSlots };

            // GPU slots are bounded; when all are in use, the oldest is taken over early.
            if ( available == kInvalidParticleTextureIndex && full ) {
                available = oldest;
            }

            if ( available == kInvalidParticleTextureIndex ) {
                available = as<u32>( mTextureSlots.size() );
                mTextureSlots.emplace_back();
            }

            mTextureSlots[available].mTexture = texture;
            mSpawnTextureIndex = available;
        }
    }

    auto ParticleEmitterInstance::UpdateParticle( Particle &particle, f32 timeStep ) const -> void {
        particle.mSize = particle.mBaseSize;
        particle.mColor = particle.mBaseColor;

        for ( const auto &module: mEmitter->GetDescription().GetStack( ParticleStage::eParticleUpdate ) ) {
            if ( module.mEnabled ) {
                EvaluateParticleUpdateModule( module, particle, timeStep );
            }
        }

        // Forces changed the velocity; the position follows ( semi-implicit Euler ).
        particle.mPosition += particle.mVelocity * timeStep;
    }

    auto ParticleEmitterInstance::Spawn( const float4x4 &world, u32 count, const ParticleMeshPose *mesh ) -> void {
        const auto &stack{ mEmitter->GetDescription().GetStack( ParticleStage::eParticleSpawn ) };

        for ( u32 spawned{}; spawned < count; ++spawned ) {
            ParticleSpawnState state{ .mMesh = mesh };
            state.mParticle.mTextureIndex = mSpawnTextureIndex;
            state.mParticle.mRandom = mRandom.Next();

            for ( const auto &module: stack ) {
                if ( module.mEnabled ) {
                    EvaluateParticleSpawnModule( module, state, mRandom );
                }
            }

            if ( !state.mIsBorn ) {
                continue;
            }

            // Into world space. The emitter's scale moves positions but never changes speeds.
            auto &particle{ state.mParticle };
            particle.mPosition = float3{ world * float4{ state.mLocalPosition, 1.0f } };

            const auto direction{ float3{ world * float4{ state.mLocalDirection, 0.0f } } };
            const auto length{ glm::length( direction ) };
            particle.mVelocity = ( length > 0.0f ? direction / length : state.mLocalDirection ) * state.mSpeed;

            // Size, colour and fade at age 0, before the particle is first drawn.
            UpdateParticle( particle, 0.0f );

            if ( particle.mTextureIndex != kInvalidParticleTextureIndex ) {
                ++mTextureSlots[particle.mTextureIndex].mLiveCount;
            }

            mParticles.push_back( particle );
        }
    }

    auto ParticleEmitterInstance::Emit( const float4x4 &world, u32 count, const ParticleMeshPose *mesh ) -> void {
        if ( count == 0 ) {
            return;
        }

        mSpawnedParticles += count;

        if ( !IsGpu() ) {
            Spawn( world, count, mesh );
            return;
        }

        // The GPU enforces the capacity; a queue left untaken never holds more than one emitter's worth.
        mGpuWork.mSpawns = eastl::min( mGpuWork.mSpawns + count, kMaxEmitterParticles );
        mGpuWork.mTextureSlot = mSpawnTextureIndex;

        if ( mSpawnTextureIndex != kInvalidParticleTextureIndex ) {
            mTextureSlots[mSpawnTextureIndex].mReleaseTime = mElapsed + mEmitter->GetDescription().GetMaxLifetime();
        }
    }

    auto ParticleEmitterInstance::CountSpawns( f32 timeStep, f32 emissionTime, f32 distance ) -> u32 {
        const auto &description{ mEmitter->GetDescription() };
        const auto &stack{ description.GetStack( ParticleStage::eEmitterUpdate ) };

        mSpawnRemainders.resize( stack.size() );

        const auto previous{ mElapsed - timeStep };
        u64 requested{};

        // Whole spawns now, the fraction carried to the next step.
        const auto take{ [this]( usize index, f64 amount ) -> u64 {
            mSpawnRemainders[index] += amount;
            const auto whole{ std::floor( mSpawnRemainders[index] ) };
            mSpawnRemainders[index] -= whole;
            return static_cast<u64>( whole );
        } };

        for ( usize index{}; index < stack.size(); ++index ) {
            const auto &module{ stack[index] };

            if ( !module.mEnabled ) {
                continue;
            }

            switch ( module.mType ) {
                case ParticleModuleType::eSpawnRate:
                    requested += take( index, f64{ module.GetFloat( SpawnRateParameters::kRate ) } * emissionTime );
                    break;

                case ParticleModuleType::eSpawnPerDistance:
                    // Only while emitting, so a finished emitter dragged around stays quiet.
                    if ( emissionTime > 0.0f ) {
                        requested += take( index, f64{ module.GetFloat( SpawnPerDistanceParameters::kPerUnit ) } * distance );
                    }
                    break;

                case ParticleModuleType::eSpawnBurst: {
                    // Fires when the step crosses its time; looping emitters fire once per loop.
                    const auto time{ module.GetFloat( SpawnBurstParameters::kTime ) };
                    const auto loop{ description.mLooping ? std::fmod( previous, description.mDuration ) : previous };
                    const auto end{ loop + timeStep };
                    const bool wrapped{ description.mLooping && end > description.mDuration && time < end - description.mDuration };
                    const bool crossed{ time < description.mDuration && ( ( time >= loop && time < end ) || wrapped ) };

                    if ( crossed ) {
                        requested += static_cast<u64>( module.GetFloat( SpawnBurstParameters::kCount ) );
                    }
                    break;
                }

                default:
                    break;
            }
        }

        return static_cast<u32>( eastl::min<u64>( requested, kMaxEmitterParticles ) );
    }

    auto ParticleEmitterInstance::Step( f32 timeStep, const float4x4 &world, const ParticleMeshPose *mesh ) -> void {
        const auto &description{ mEmitter->GetDescription() };

        // The GPU target integrates its particles in the world's GPU simulation.
        if ( IsGpu() ) {
            mGpuWork.mSteps = eastl::min( mGpuWork.mSteps + 1, kMaxCatchUpSteps );
        }

        // Swap-remove expired particles. Rendering sorts a separate snapshot, so storage
        // order does not matter.
        for ( usize index{}; index < mParticles.size(); ) {
            auto &particle{ mParticles[index] };
            particle.mAge += timeStep;

            if ( particle.mAge >= particle.mLifetime ) {
                if ( particle.mTextureIndex != kInvalidParticleTextureIndex ) {
                    --mTextureSlots[particle.mTextureIndex].mLiveCount;
                }

                particle = mParticles.back();
                mParticles.pop_back();
                continue;
            }

            UpdateParticle( particle, timeStep );
            ++index;
        }

        const auto emissionTime{ description.mLooping ? timeStep : eastl::clamp( description.mDuration - mElapsed, 0.0f, timeStep ) };
        mElapsed += timeStep;

        const float3 origin{ world[3] };
        const auto distance{ glm::length( origin - mPreviousOrigin ) };
        mPreviousOrigin = origin;

        if ( !mEmitting ) {
            return;
        }

        const auto requested{ CountSpawns( timeStep, emissionTime, distance ) };

        if ( IsGpu() ) {
            Emit( world, requested, mesh );
            return;
        }

        // Lowering the capacity lets existing particles expire naturally.
        const auto live{ eastl::min( description.mCapacity, as<u32>( mParticles.size() ) ) };
        const auto count{ eastl::min( requested, description.mCapacity - live ) };

        mDroppedParticles += requested - count;
        Emit( world, count, mesh );
    }

    auto ParticleEmitterInstance::Update( f32 timeStep, const float4x4 &world, u64 entitySeed, const ParticleMeshPose *mesh ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mEmitter || mPlayback != ParticlePlayback::ePlaying || timeStep <= 0 ) {
            return;
        }

        const auto start{ std::chrono::steady_clock::now() };

        const auto &description{ mEmitter->GetDescription() };

        BindSpawnTexture();

        // Each entity gets its own stream from the emitter seed, so copies do not move in step.
        const auto seed{ description.mSeed ^ as<u32>( entitySeed ) ^ as<u32>( entitySeed >> 32 ) };

        if ( !mStarted || seed != mAppliedSeed ) {
            mAppliedSeed = seed;
            mRandom.mState = eastl::max( seed, 1u );
        }

        if ( !mStarted ) {
            mStarted = true;
            mParticles.reserve( description.mCapacity );
            mPreviousOrigin = float3{ world[3] };

            // The emitter spawn stack runs once: its bursts fire as the emitter starts.
            if ( mEmitting ) {
                u32 burst{};

                for ( const auto &module: description.GetStack( ParticleStage::eEmitterSpawn ) ) {
                    if ( module.mEnabled && module.mType == ParticleModuleType::eSpawnBurst ) {
                        burst += static_cast<u32>( module.GetFloat( SpawnBurstParameters::kCount ) );
                    }
                }

                Emit( world, eastl::min( burst, description.mCapacity ), mesh );
            }
        }

        mGpuWork.mWorld = world;

        mTimeAccumulator = eastl::min( mTimeAccumulator + timeStep, kFixedStep * kMaxCatchUpSteps );

        while ( mTimeAccumulator >= kFixedStep ) {
            Step( static_cast<f32>( kFixedStep ), world, mesh );
            mTimeAccumulator -= kFixedStep;
            ++mSimulationTick;
        }

        const bool finished{ !mEmitting || ( !description.mLooping && mElapsed >= description.mDuration ) };

        // The GPU target cannot count its particles without a readback: it stops once the
        // last particle it may have spawned has surely died.
        const auto emissionEnd{ description.mLooping ? mEmissionEnd : eastl::min( mEmissionEnd, description.mDuration ) };
        const bool drained{ IsGpu() ? mElapsed >= emissionEnd + description.GetMaxLifetime() : mParticles.empty() };

        if ( finished && drained ) {
            mPlayback = ParticlePlayback::eStopped;
        }

        mUpdateMilliseconds = std::chrono::duration<f32, std::milli>( std::chrono::steady_clock::now() - start ).count();
    }

}// namespace mikoto::particles
