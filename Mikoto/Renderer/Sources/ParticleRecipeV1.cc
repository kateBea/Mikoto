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

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Renderer/Particle/ParticleRecipeV1.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    static constexpr u32 kVersion{ 1 };
    static constexpr f32 kFullTurnDegrees{ 360.0f };

    template<typename T>
    static auto ReadValue( const YAML::Node &node, core::cstr key, T &value ) -> void {
        if ( const auto field{ node[key] } ) {
            value = field.as<T>();
        }
    }

    template<i32 Count, typename Vector>
    static auto ReadVector( const YAML::Node &node, core::cstr key, Vector &value ) -> void {
        const auto field{ node[key] };

        if ( !field ) {
            return;
        }

        if ( !field.IsSequence() || field.size() != Count ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Invalid particle {}.", key ).c_str() );
        }

        for ( i32 index{}; index < Count; ++index ) {
            value[index] = field[index].template as<f32>();
        }
    }

    auto ParticleRecipeV1::Deserialize( const YAML::Node &node ) -> ParticleRecipeV1 {
        if ( !node.IsMap() || node["Version"].as<u32>( kVersion ) != kVersion ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported particle emitter format." );
        }

        ParticleRecipeV1 recipe{};

        ReadValue( node, "MaxParticles", recipe.mMaxParticles );
        ReadValue( node, "BurstCount", recipe.mBurstCount );
        ReadValue( node, "Seed", recipe.mSeed );
        ReadValue( node, "EmissionRate", recipe.mEmissionRate );
        ReadValue( node, "Lifetime", recipe.mLifetime );
        ReadValue( node, "LifetimeVariation", recipe.mLifetimeVariation );
        ReadValue( node, "Speed", recipe.mSpeed );
        ReadValue( node, "SpeedVariation", recipe.mSpeedVariation );
        ReadValue( node, "Radius", recipe.mRadius );
        ReadValue( node, "ConeAngle", recipe.mConeAngle );
        ReadValue( node, "Drag", recipe.mDrag );
        ReadValue( node, "Duration", recipe.mDuration );
        ReadValue( node, "StartSize", recipe.mStartSize );
        ReadValue( node, "EndSize", recipe.mEndSize );
        ReadValue( node, "AngularSpeed", recipe.mAngularSpeed );
        ReadValue( node, "Softness", recipe.mSoftness );
        ReadValue( node, "Looping", recipe.mLooping );
        ReadValue( node, "FadeEnabled", recipe.mFadeEnabled );
        ReadValue( node, "FadeIn", recipe.mFadeIn );
        ReadValue( node, "FadeOut", recipe.mFadeOut );

        ReadVector<3>( node, "Direction", recipe.mDirection );
        ReadVector<3>( node, "Acceleration", recipe.mAcceleration );
        ReadVector<4>( node, "StartColor", recipe.mStartColor );
        ReadVector<4>( node, "EndColor", recipe.mEndColor );

        return recipe;
    }

    auto ParticleRecipeV1::ToDescription() const -> ParticleEmitterDescription {
        ParticleEmitterDescription description{
            .mCapacity = mMaxParticles,
            .mSeed = mSeed,
            .mDuration = mDuration,
            .mLooping = mLooping,
            .mSprite = { .mSoftness = mSoftness },
        };

        const auto add{ [&description]( ParticleStage stage, ParticleModuleType type ) -> ParticleModule & {
            return description.GetStack( stage ).emplace_back( ParticleModule::Create( type ) );
        } };

        // Version 1 spawned its burst once, when the emitter started.
        if ( mBurstCount > 0 ) {
            add( ParticleStage::eEmitterSpawn, ParticleModuleType::eSpawnBurst )
                .SetValue( SpawnBurstParameters::kCount, float4{ static_cast<f32>( mBurstCount ), 0, 0, 0 } );
        }

        add( ParticleStage::eEmitterUpdate, ParticleModuleType::eSpawnRate )
            .SetValue( SpawnRateParameters::kRate, float4{ mEmissionRate, 0, 0, 0 } );

        add( ParticleStage::eParticleSpawn, ParticleModuleType::eShapeLocation )
            .SetValue( ShapeLocationParameters::kShape, float4{ static_cast<f32>( ParticleShape::eSphere ), 0, 0, 0 } )
            .SetValue( ShapeLocationParameters::kRadius, float4{ mRadius, 0, 0, 0 } );

        add( ParticleStage::eParticleSpawn, ParticleModuleType::eInitialVelocity )
            .SetValue( InitialVelocityParameters::kMode, float4{ static_cast<f32>( ParticleVelocityMode::eCone ), 0, 0, 0 } )
            .SetValue( InitialVelocityParameters::kDirection, float4{ mDirection, 0 } )
            .SetValue( InitialVelocityParameters::kConeAngle, float4{ mConeAngle, 0, 0, 0 } )
            .SetValue( InitialVelocityParameters::kSpeed, float4{ mSpeed, 0, 0, 0 } )
            .SetValue( InitialVelocityParameters::kSpeedVariation, float4{ mSpeedVariation, 0, 0, 0 } );

        add( ParticleStage::eParticleSpawn, ParticleModuleType::eInitialLifetime )
            .SetValue( InitialLifetimeParameters::kLifetime, float4{ mLifetime, 0, 0, 0 } )
            .SetValue( InitialLifetimeParameters::kVariation, float4{ mLifetimeVariation, 0, 0, 0 } );

        add( ParticleStage::eParticleSpawn, ParticleModuleType::eInitialSize )
            .SetValue( InitialSizeParameters::kSize, float4{ mStartSize, 0, 0, 0 } );

        add( ParticleStage::eParticleSpawn, ParticleModuleType::eInitialColor )
            .SetValue( InitialColorParameters::kColor, mStartColor );

        add( ParticleStage::eParticleSpawn, ParticleModuleType::eInitialRotation )
            .SetValue( InitialRotationParameters::kMinimum, float4{ 0.0f } )
            .SetValue( InitialRotationParameters::kMaximum, float4{ kFullTurnDegrees, 0, 0, 0 } );

        // Velocity changed as ( v + a * dt ) * exp( -drag * dt ): acceleration first, then drag.
        add( ParticleStage::eParticleUpdate, ParticleModuleType::eAcceleration )
            .SetValue( AccelerationParameters::kAcceleration, float4{ mAcceleration, 0 } );

        add( ParticleStage::eParticleUpdate, ParticleModuleType::eDrag )
            .SetValue( DragParameters::kDrag, float4{ mDrag, 0, 0, 0 } );

        // Size and colour were linear from start to end over the life.
        add( ParticleStage::eParticleUpdate, ParticleModuleType::eSizeOverLife )
            .SetCurve( SizeOverLifeParameters::kSize, ParticleCurve::Line( float4{ mStartSize, 0, 0, 0 }, float4{ mEndSize, 0, 0, 0 } ) );

        add( ParticleStage::eParticleUpdate, ParticleModuleType::eColorOverLife )
            .SetCurve( ColorOverLifeParameters::kColor, ParticleCurve::Line( mStartColor, mEndColor ) );

        if ( mFadeEnabled ) {
            add( ParticleStage::eParticleUpdate, ParticleModuleType::eAlphaFade )
                .SetValue( AlphaFadeParameters::kFadeIn, float4{ mFadeIn, 0, 0, 0 } )
                .SetValue( AlphaFadeParameters::kFadeOut, float4{ mFadeOut, 0, 0, 0 } );
        }

        add( ParticleStage::eParticleUpdate, ParticleModuleType::eRotationRate )
            .SetValue( RotationRateParameters::kSpeed, float4{ mAngularSpeed, 0, 0, 0 } );

        description.Sanitize();
        return description;
    }

}// namespace mikoto::renderer
