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

#include <cmath>
#include <string>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Particles/ParticleMeshSampling.hh>
#include <Particles/ParticleModules.hh>

namespace mikoto::particles {

    using namespace mikoto::core;

    // =================================================
    // Curves and particles
    // =================================================

    auto ParticleCurve::Constant( const float4 &value ) -> ParticleCurve {
        ParticleCurve curve{};
        curve.AddKey( 0.0f, value );
        return curve;
    }

    auto ParticleCurve::Line( const float4 &birth, const float4 &death ) -> ParticleCurve {
        ParticleCurve curve{};
        curve.AddKey( 0.0f, birth );
        curve.AddKey( 1.0f, death );
        return curve;
    }

    auto ParticleCurve::AddKey( f32 time, const float4 &value ) -> void {
        if ( mCount == kMaxKeys ) {
            return;
        }

        time = glm::clamp( time, 0.0f, 1.0f );

        // Insertion keeps keys sorted by time; equal times keep insertion order.
        auto index{ mCount };

        while ( index > 0 && mTimes[index - 1] > time ) {
            mTimes[index] = mTimes[index - 1];
            mValues[index] = mValues[index - 1];
            --index;
        }

        mTimes[index] = time;
        mValues[index] = value;
        ++mCount;
    }

    auto ParticleCurve::RemoveKey( u32 index ) -> void {
        if ( index >= mCount ) {
            return;
        }

        for ( auto next{ index + 1 }; next < mCount; ++next ) {
            mTimes[next - 1] = mTimes[next];
            mValues[next - 1] = mValues[next];
        }

        --mCount;
    }

    auto ParticleCurve::Sanitize() -> void {
        mCount = eastl::min( mCount, kMaxKeys );

        ParticleCurve sorted{};

        for ( u32 index{}; index < mCount; ++index ) {
            sorted.AddKey( mTimes[index], mValues[index] );
        }

        *this = sorted;
    }

    auto ParticleCurve::Evaluate( f32 age ) const -> float4 {
        if ( mCount == 0 ) {
            return float4{ 0.0f };
        }

        if ( age <= mTimes[0] ) {
            return mValues[0];
        }

        for ( u32 index{ 1 }; index < mCount; ++index ) {
            if ( age <= mTimes[index] ) {
                const auto span{ mTimes[index] - mTimes[index - 1] };
                const auto t{ span > 0.0f ? ( age - mTimes[index - 1] ) / span : 1.0f };

                return glm::mix( mValues[index - 1], mValues[index], t );
            }
        }

        return mValues[mCount - 1];
    }

    auto ParticleCurve::operator==( const ParticleCurve &other ) const -> bool {
        if ( mCount != other.mCount ) {
            return false;
        }

        for ( u32 index{}; index < mCount; ++index ) {
            if ( mTimes[index] != other.mTimes[index] || mValues[index] != other.mValues[index] ) {
                return false;
            }
        }

        return true;
    }

    auto Particle::GetNormalizedAge() const -> f32 {
        return glm::clamp( mAge / mLifetime, 0.0f, 1.0f );
    }

    // =================================================
    // Module library
    // =================================================

    static constexpr u32 StageBit( ParticleStage stage ) {
        return 1u << static_cast<u32>( stage );
    }

    // Generous limits: authoring clamps, not physics.
    static constexpr f32 kMaxRate{ 100000.0f };
    static constexpr f32 kMaxDuration{ 3600.0f };
    static constexpr f32 kMaxDistance{ 1000.0f };
    static constexpr f32 kMaxSpeed{ 1000.0f };
    static constexpr f32 kMaxLifetime{ 300.0f };
    static constexpr f32 kMinLifetime{ 0.02f };
    static constexpr f32 kMaxLifetimeVariation{ 0.95f };
    static constexpr f32 kMaxAcceleration{ 10000.0f };
    static constexpr f32 kMaxDrag{ 100.0f };
    static constexpr f32 kMaxAngularSpeed{ 100.0f };
    static constexpr f32 kMaxColor{ 100.0f };// HDR colours drive bloom.
    static constexpr f32 kFullTurnDegrees{ 360.0f };

    static constexpr core::cstr kShapeOptions[]{ "point", "sphere", "box", "disk" };
    static constexpr core::cstr kVelocityModeOptions[]{ "cone", "radial", "normal" };
    static constexpr core::cstr kMeshSourceOptions[]{ "surface", "vertices" };
    static constexpr core::cstr kCollisionResponseOptions[]{ "bounce", "stop", "kill" };

    using Kind = ParticleParameterKind;

    static const ParticleParameterDescriptor kSpawnRate[]{
        { .mKey = "rate", .mKind = Kind::eFloat, .mDefault = { 100.0f, 0, 0, 0 }, .mMin = 0.0f, .mMax = kMaxRate },
    };

    static const ParticleParameterDescriptor kSpawnBurst[]{
        { .mKey = "count", .mKind = Kind::eInteger, .mDefault = { 10.0f, 0, 0, 0 }, .mMin = 0.0f, .mMax = static_cast<f32>( kMaxEmitterParticles ) },
        { .mKey = "time", .mKind = Kind::eFloat, .mDefault = { 0.0f, 0, 0, 0 }, .mMin = 0.0f, .mMax = kMaxDuration },
    };

    static const ParticleParameterDescriptor kSpawnPerDistance[]{
        { .mKey = "per_unit", .mKind = Kind::eFloat, .mDefault = { 10.0f, 0, 0, 0 }, .mMin = 0.0f, .mMax = kMaxRate },
    };

    static const ParticleParameterDescriptor kShapeLocation[]{
        { .mKey = "shape", .mKind = Kind::eEnum, .mDefault = { static_cast<f32>( ParticleShape::eSphere ), 0, 0, 0 }, .mOptions = kShapeOptions },
        { .mKey = "radius", .mKind = Kind::eFloat, .mDefault = { 0.15f, 0, 0, 0 }, .mMin = 0.0f, .mMax = kMaxDistance },
        { .mKey = "extent", .mKind = Kind::eFloat3, .mDefault = { 0.5f, 0.5f, 0.5f, 0 }, .mMin = 0.0f, .mMax = kMaxDistance },
        { .mKey = "surface_only", .mKind = Kind::eBool },
    };

    static const ParticleParameterDescriptor kMeshLocation[]{
        { .mKey = "source", .mKind = Kind::eEnum, .mDefault = { static_cast<f32>( ParticleMeshSource::eSurface ), 0, 0, 0 }, .mOptions = kMeshSourceOptions },
        { .mKey = "offset", .mKind = Kind::eFloat, .mDefault = { 0.0f, 0, 0, 0 }, .mMin = -kMaxDistance, .mMax = kMaxDistance },
    };

    static const ParticleParameterDescriptor kWaterCrests[]{
        { .mKey = "radius", .mKind = Kind::eFloat, .mDefault = { 40.0f, 0, 0, 0 }, .mMin = 1.0f, .mMax = kMaxDistance },
        { .mKey = "foam", .mKind = Kind::eFloat, .mDefault = { 0.35f, 0, 0, 0 }, .mMin = 0.0f, .mMax = 1.0f },
        { .mKey = "follow_view", .mKind = Kind::eBool, .mDefault = { 1.0f, 0, 0, 0 } },
    };

    static const ParticleParameterDescriptor kInitialVelocity[]{
        { .mKey = "mode", .mKind = Kind::eEnum, .mDefault = { static_cast<f32>( ParticleVelocityMode::eCone ), 0, 0, 0 }, .mOptions = kVelocityModeOptions },
        { .mKey = "direction", .mKind = Kind::eFloat3, .mDefault = { 0.0f, 1.0f, 0.0f, 0 }, .mMin = -1.0f, .mMax = 1.0f },
        { .mKey = "cone_angle", .mKind = Kind::eFloat, .mDefault = { 20.0f, 0, 0, 0 }, .mMin = 0.0f, .mMax = 180.0f },
        { .mKey = "speed", .mKind = Kind::eFloat, .mDefault = { 2.0f, 0, 0, 0 }, .mMin = 0.0f, .mMax = kMaxSpeed },
        { .mKey = "speed_variation", .mKind = Kind::eFloat, .mDefault = { 0.5f, 0, 0, 0 }, .mMin = 0.0f, .mMax = 1.0f },
    };

    static const ParticleParameterDescriptor kInitialLifetime[]{
        { .mKey = "lifetime", .mKind = Kind::eFloat, .mDefault = { 2.0f, 0, 0, 0 }, .mMin = kMinLifetime, .mMax = kMaxLifetime },
        { .mKey = "variation", .mKind = Kind::eFloat, .mDefault = { 0.25f, 0, 0, 0 }, .mMin = 0.0f, .mMax = kMaxLifetimeVariation },
    };

    static const ParticleParameterDescriptor kInitialSize[]{
        { .mKey = "size", .mKind = Kind::eFloat, .mDefault = { 0.15f, 0, 0, 0 }, .mMin = 0.0f, .mMax = kMaxDistance },
        { .mKey = "variation", .mKind = Kind::eFloat, .mDefault = { 0.0f, 0, 0, 0 }, .mMin = 0.0f, .mMax = 1.0f },
    };

    static const ParticleParameterDescriptor kInitialColor[]{
        { .mKey = "color", .mKind = Kind::eColor, .mDefault = { 1.0f, 1.0f, 1.0f, 1.0f }, .mMin = 0.0f, .mMax = kMaxColor },
    };

    static const ParticleParameterDescriptor kInitialRotation[]{
        { .mKey = "minimum", .mKind = Kind::eFloat, .mDefault = { 0.0f, 0, 0, 0 }, .mMin = -kFullTurnDegrees, .mMax = kFullTurnDegrees },
        { .mKey = "maximum", .mKind = Kind::eFloat, .mDefault = { kFullTurnDegrees, 0, 0, 0 }, .mMin = -kFullTurnDegrees, .mMax = kFullTurnDegrees },
    };

    static const ParticleParameterDescriptor kAcceleration[]{
        { .mKey = "acceleration", .mKind = Kind::eFloat3, .mDefault = { 0.0f, -0.5f, 0.0f, 0 }, .mMin = -kMaxAcceleration, .mMax = kMaxAcceleration },
    };

    static const ParticleParameterDescriptor kDrag[]{
        { .mKey = "drag", .mKind = Kind::eFloat, .mDefault = { 0.1f, 0, 0, 0 }, .mMin = 0.0f, .mMax = kMaxDrag },
    };

    static const ParticleParameterDescriptor kSizeOverLife[]{
        { .mKey = "size", .mKind = Kind::eCurve, .mDefault = { 0.15f, 0, 0, 0 }, .mDefaultEnd = { 0.45f, 0, 0, 0 }, .mMin = 0.0f, .mMax = kMaxDistance },
    };

    static const ParticleParameterDescriptor kColorOverLife[]{
        { .mKey = "color", .mKind = Kind::eColorCurve, .mDefault = { 1.0f, 0.45f, 0.08f, 0.8f }, .mDefaultEnd = { 0.25f, 0.08f, 0.02f, 0.0f }, .mMin = 0.0f, .mMax = kMaxColor },
    };

    static const ParticleParameterDescriptor kAlphaFade[]{
        { .mKey = "fade_in", .mKind = Kind::eFloat, .mDefault = { 0.05f, 0, 0, 0 }, .mMin = 0.0f, .mMax = 1.0f },
        { .mKey = "fade_out", .mKind = Kind::eFloat, .mDefault = { 0.25f, 0, 0, 0 }, .mMin = 0.0f, .mMax = 1.0f },
    };

    static const ParticleParameterDescriptor kRotationRate[]{
        { .mKey = "speed", .mKind = Kind::eFloat, .mDefault = { 0.5f, 0, 0, 0 }, .mMin = -kMaxAngularSpeed, .mMax = kMaxAngularSpeed },
    };

    static const ParticleParameterDescriptor kCollision[]{
        { .mKey = "response", .mKind = Kind::eEnum, .mDefault = { static_cast<f32>( ParticleCollisionResponse::eBounce ), 0, 0, 0 }, .mOptions = kCollisionResponseOptions },
        { .mKey = "restitution", .mKind = Kind::eFloat, .mDefault = { 0.5f, 0, 0, 0 }, .mMin = 0.0f, .mMax = 1.0f },
        { .mKey = "friction", .mKind = Kind::eFloat, .mDefault = { 0.2f, 0, 0, 0 }, .mMin = 0.0f, .mMax = 1.0f },
    };

    static constexpr u32 kSpawnStages{ StageBit( ParticleStage::eEmitterUpdate ) };
    static constexpr u32 kBurstStages{ StageBit( ParticleStage::eEmitterSpawn ) | StageBit( ParticleStage::eEmitterUpdate ) };
    static constexpr u32 kInitialStages{ StageBit( ParticleStage::eParticleSpawn ) };
    static constexpr u32 kUpdateStages{ StageBit( ParticleStage::eParticleUpdate ) };

    // In ParticleModuleType order.
    static const ParticleModuleDescriptor kModules[]{
        { ParticleModuleType::eSpawnRate, "spawn_rate", kSpawnStages, kSpawnRate },
        { ParticleModuleType::eSpawnBurst, "spawn_burst", kBurstStages, kSpawnBurst },
        { ParticleModuleType::eSpawnPerDistance, "spawn_per_distance", kSpawnStages, kSpawnPerDistance },
        { ParticleModuleType::eShapeLocation, "shape_location", kInitialStages, kShapeLocation },
        { ParticleModuleType::eInitialVelocity, "initial_velocity", kInitialStages, kInitialVelocity },
        { ParticleModuleType::eInitialLifetime, "initial_lifetime", kInitialStages, kInitialLifetime },
        { ParticleModuleType::eInitialSize, "initial_size", kInitialStages, kInitialSize },
        { ParticleModuleType::eInitialColor, "initial_color", kInitialStages, kInitialColor },
        { ParticleModuleType::eInitialRotation, "initial_rotation", kInitialStages, kInitialRotation },
        { ParticleModuleType::eAcceleration, "acceleration", kUpdateStages, kAcceleration },
        { ParticleModuleType::eDrag, "drag", kUpdateStages, kDrag },
        { ParticleModuleType::eSizeOverLife, "size_over_life", kUpdateStages, kSizeOverLife },
        { ParticleModuleType::eColorOverLife, "color_over_life", kUpdateStages, kColorOverLife },
        { ParticleModuleType::eAlphaFade, "alpha_fade", kUpdateStages, kAlphaFade },
        { ParticleModuleType::eRotationRate, "rotation_rate", kUpdateStages, kRotationRate },
        { ParticleModuleType::eCollision, "collision", kUpdateStages, kCollision },
        { ParticleModuleType::eMeshLocation, "mesh_location", kInitialStages, kMeshLocation },
        { ParticleModuleType::eWaterCrests, "water_crests", kInitialStages, kWaterCrests },
    };

    static constexpr core::cstr kStageKeys[kParticleStageCount]{ "emitter_spawn", "emitter_update", "particle_spawn", "particle_update" };

    auto ParticleModuleDescriptor::AllowsStage( ParticleStage stage ) const -> bool {
        return ( mStages & StageBit( stage ) ) != 0;
    }

    auto GetParticleModuleDescriptor( ParticleModuleType type ) -> const ParticleModuleDescriptor & {
        const auto index{ static_cast<usize>( type ) };

        if ( index >= eastl::size( kModules ) ) {
            MKT_THROW_INVALID_ARGUMENT( "Unknown particle module type." );
        }

        return kModules[index];
    }

    auto GetParticleModuleDescriptors() -> eastl::span<const ParticleModuleDescriptor> {
        return kModules;
    }

    auto GetParticleStageKey( ParticleStage stage ) -> core::cstr {
        return kStageKeys[static_cast<usize>( stage )];
    }

    // =================================================
    // Modules
    // =================================================

    auto ParticleModule::Create( ParticleModuleType type ) -> ParticleModule {
        ParticleModule module{ .mType = type };

        for ( const auto &parameter: GetParticleModuleDescriptor( type ).mParameters ) {
            const bool isCurve{ parameter.mKind == Kind::eCurve || parameter.mKind == Kind::eColorCurve };

            module.mParameters.push_back( ParticleParameter{
                .mValue = parameter.mDefault,
                .mCurve = isCurve ? ParticleCurve::Line( parameter.mDefault, parameter.mDefaultEnd ) : ParticleCurve{},
            } );
        }

        return module;
    }

    auto ParticleModule::GetDescriptor() const -> const ParticleModuleDescriptor & {
        return GetParticleModuleDescriptor( mType );
    }

    auto ParticleModule::HasLinks() const -> bool {
        return eastl::any_of( mParameters.begin(), mParameters.end(), []( const ParticleParameter &parameter ) { return !parameter.mLink.empty(); } );
    }

    auto ParticleModule::GetFloat( u32 index ) const -> f32 {
        return mParameters[index].mValue.x;
    }

    auto ParticleModule::GetFloat3( u32 index ) const -> float3 {
        return float3{ mParameters[index].mValue };
    }

    auto ParticleModule::GetColor( u32 index ) const -> float4 {
        return mParameters[index].mValue;
    }

    auto ParticleModule::GetBool( u32 index ) const -> bool {
        return mParameters[index].mValue.x != 0.0f;
    }

    auto ParticleModule::GetOption( u32 index ) const -> u32 {
        return static_cast<u32>( mParameters[index].mValue.x );
    }

    auto ParticleModule::GetCurve( u32 index ) const -> const ParticleCurve & {
        return mParameters[index].mCurve;
    }

    auto ParticleModule::SetValue( u32 index, const float4 &value ) -> ParticleModule & {
        mParameters[index].mValue = value;
        return *this;
    }

    auto ParticleModule::SetCurve( u32 index, const ParticleCurve &curve ) -> ParticleModule & {
        mParameters[index].mCurve = curve;
        return *this;
    }

    // The key of a linked value in files.
    static constexpr core::cstr kLinkKey{ "Parameter" };

    // Colour channels stay within [0, max]; alpha within [0, 1].
    static auto ClampColor( float4 color, f32 maximum ) -> float4 {
        color = glm::clamp( color, float4{ 0.0f }, float4{ maximum } );
        color.a = glm::min( color.a, 1.0f );
        return color;
    }

    auto ParticleModule::Sanitize() -> void {
        const auto &descriptors{ GetDescriptor().mParameters };

        // Files written by a newer or older library may have a different parameter count.
        while ( mParameters.size() < descriptors.size() ) {
            const auto &parameter{ descriptors[mParameters.size()] };
            mParameters.push_back( ParticleParameter{ .mValue = parameter.mDefault, .mCurve = ParticleCurve::Line( parameter.mDefault, parameter.mDefaultEnd ) } );
        }

        mParameters.resize( descriptors.size() );

        for ( usize index{}; index < descriptors.size(); ++index ) {
            const auto &descriptor{ descriptors[index] };
            auto &parameter{ mParameters[index] };
            auto &value{ parameter.mValue };

            switch ( descriptor.mKind ) {
                case Kind::eFloat:
                    value.x = glm::clamp( value.x, descriptor.mMin, descriptor.mMax );
                    break;
                case Kind::eInteger:
                    value.x = glm::clamp( std::round( value.x ), descriptor.mMin, descriptor.mMax );
                    break;
                case Kind::eFloat3:
                    value = float4{ glm::clamp( float3{ value }, float3{ descriptor.mMin }, float3{ descriptor.mMax } ), 0.0f };
                    break;
                case Kind::eColor:
                    value = ClampColor( value, descriptor.mMax );
                    break;
                case Kind::eBool:
                    value.x = value.x != 0.0f ? 1.0f : 0.0f;
                    break;
                case Kind::eEnum:
                    value.x = glm::clamp( std::round( value.x ), 0.0f, static_cast<f32>( descriptor.mOptions.size() - 1 ) );
                    break;
                case Kind::eCurve:
                case Kind::eColorCurve: {
                    auto &curve{ parameter.mCurve };
                    curve.Sanitize();

                    // An emptied curve falls back to the default line.
                    if ( curve.mCount == 0 ) {
                        curve = ParticleCurve::Line( descriptor.mDefault, descriptor.mDefaultEnd );
                    }

                    for ( u32 key{}; key < curve.mCount; ++key ) {
                        auto &point{ curve.mValues[key] };
                        point = descriptor.mKind == Kind::eCurve
                                    ? float4{ glm::clamp( point.x, descriptor.mMin, descriptor.mMax ), 0.0f, 0.0f, 0.0f }
                                    : ClampColor( point, descriptor.mMax );
                    }
                    break;
                }
            }
        }
    }

    static auto EmitSequence( yaml::Emitter &out, const f32 *values, usize count ) -> void {
        out << yaml::kFlow << yaml::kBeginSequence;

        for ( usize index{}; index < count; ++index ) {
            out << values[index];
        }

        out << yaml::kEndSequence;
    }

    static auto ReadSequence( const yaml::Node &node, usize count, core::cstr key ) -> float4 {
        if ( !node.IsSequence() || node.size() != count ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Particle parameter '{}' needs {} numbers.", key, count ).c_str() );
        }

        float4 value{};

        for ( usize index{}; index < count; ++index ) {
            value[static_cast<i32>( index )] = node[index].as<f32>();
        }

        return value;
    }

    auto WriteParticleValue( yaml::Emitter &out, ParticleParameterKind kind, const float4 &value ) -> void {
        switch ( kind ) {
            case Kind::eFloat:
                out << value.x;
                break;
            case Kind::eInteger:
                out << static_cast<i32>( value.x );
                break;
            case Kind::eFloat3:
                EmitSequence( out, &value.x, 3 );
                break;
            case Kind::eColor:
                EmitSequence( out, &value.x, 4 );
                break;
            case Kind::eBool:
                out << ( value.x != 0.0f );
                break;
            default:
                MKT_THROW_INVALID_ARGUMENT( "Curves and options are not plain particle values." );
        }
    }

    auto ReadParticleValue( const yaml::Node &node, ParticleParameterKind kind, core::cstr key ) -> float4 {
        switch ( kind ) {
            case Kind::eFloat:
            case Kind::eInteger:
                return { node.as<f32>(), 0.0f, 0.0f, 0.0f };
            case Kind::eFloat3:
                return ReadSequence( node, 3, key );
            case Kind::eColor:
                return ReadSequence( node, 4, key );
            case Kind::eBool:
                return { node.as<bool>() ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
            default:
                MKT_THROW_INVALID_ARGUMENT( "Curves and options are not plain particle values." );
        }
    }

    auto ParticleGraphPosition::Serialize( yaml::Emitter &out ) const -> void {
        if ( mPlaced ) {
            EmitSequence( out, &mPosition.x, 2 );
        }
        else {
            out << yaml::kNull;
        }
    }

    auto ParticleGraphPosition::Deserialize( const yaml::Node &node ) -> ParticleGraphPosition {
        if ( !node || !node.IsSequence() || node.size() != 2 ) {
            return {};
        }

        return { .mPosition = { node[0].as<f32>(), node[1].as<f32>() }, .mPlaced = true };
    }

    auto ParticleModule::Serialize( yaml::Emitter &out ) const -> void {
        const auto &descriptor{ GetDescriptor() };

        out << yaml::kBeginMap;
        out << yaml::kKey << "Type" << yaml::kValue << descriptor.mKey;
        out << yaml::kKey << "Enabled" << yaml::kValue << mEnabled;

        if ( mGraph.mPlaced ) {
            out << yaml::kKey << "Graph" << yaml::kValue;
            mGraph.Serialize( out );
        }

        for ( usize index{}; index < descriptor.mParameters.size(); ++index ) {
            const auto &parameter{ descriptor.mParameters[index] };
            const auto &value{ mParameters[index].mValue };

            out << yaml::kKey << parameter.mKey << yaml::kValue;

            if ( const auto &link{ mParameters[index].mLink }; !link.empty() ) {
                out << yaml::kFlow << yaml::kBeginMap << yaml::kKey << kLinkKey << yaml::kValue << link.c_str() << yaml::kEndMap;
                continue;
            }

            switch ( parameter.mKind ) {
                case Kind::eFloat:
                case Kind::eInteger:
                case Kind::eFloat3:
                case Kind::eColor:
                case Kind::eBool:
                    WriteParticleValue( out, parameter.mKind, value );
                    break;
                case Kind::eEnum:
                    out << parameter.mOptions[static_cast<usize>( value.x )];
                    break;
                case Kind::eCurve:
                case Kind::eColorCurve: {
                    // Each key is [ time, value... ].
                    const auto &curve{ mParameters[index].mCurve };
                    const usize components{ parameter.mKind == Kind::eCurve ? 1u : 4u };

                    out << yaml::kBeginSequence;

                    for ( u32 key{}; key < curve.mCount; ++key ) {
                        f32 entry[5]{ curve.mTimes[key] };

                        for ( usize component{}; component < components; ++component ) {
                            entry[1 + component] = curve.mValues[key][static_cast<i32>( component )];
                        }

                        EmitSequence( out, entry, 1 + components );
                    }

                    out << yaml::kEndSequence;
                    break;
                }
            }
        }

        out << yaml::kEndMap;
    }

    auto ParticleModule::Deserialize( const yaml::Node &node ) -> ParticleModule {
        if ( !node.IsMap() || !node["Type"] ) {
            MKT_THROW_RUNTIME_ERROR( "A particle module needs a type." );
        }

        const auto typeKey{ node["Type"].as<std::string>() };
        const ParticleModuleDescriptor *descriptor{};

        for ( const auto &candidate: kModules ) {
            if ( typeKey == candidate.mKey ) {
                descriptor = &candidate;
            }
        }

        if ( !descriptor ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Unknown particle module '{}'.", typeKey.c_str() ).c_str() );
        }

        auto module{ Create( descriptor->mType ) };
        module.mEnabled = node["Enabled"].as<bool>( true );
        module.mGraph = ParticleGraphPosition::Deserialize( node["Graph"] );

        for ( usize index{}; index < descriptor->mParameters.size(); ++index ) {
            const auto &parameter{ descriptor->mParameters[index] };
            const auto field{ node[parameter.mKey] };

            if ( !field ) {
                continue;
            }

            auto &target{ module.mParameters[index] };

            if ( field.IsMap() && field[kLinkKey] ) {
                target.mLink = field[kLinkKey].as<std::string>().c_str();
                continue;
            }

            switch ( parameter.mKind ) {
                case Kind::eFloat:
                case Kind::eInteger:
                case Kind::eFloat3:
                case Kind::eColor:
                case Kind::eBool:
                    target.mValue = ReadParticleValue( field, parameter.mKind, parameter.mKey );
                    break;
                case Kind::eEnum: {
                    const auto option{ field.as<std::string>() };
                    const auto found{ eastl::find_if( parameter.mOptions.begin(), parameter.mOptions.end(), [&option]( core::cstr candidate ) {
                        return option == candidate;
                    } ) };

                    if ( found == parameter.mOptions.end() ) {
                        MKT_THROW_RUNTIME_ERROR( string::Format( "Unknown option '{}' for particle parameter '{}'.", option.c_str(), parameter.mKey ).c_str() );
                    }

                    target.mValue.x = static_cast<f32>( found - parameter.mOptions.begin() );
                    break;
                }
                case Kind::eCurve:
                case Kind::eColorCurve: {
                    if ( !field.IsSequence() ) {
                        MKT_THROW_RUNTIME_ERROR( string::Format( "Particle curve '{}' must be a list of keys.", parameter.mKey ).c_str() );
                    }

                    const usize components{ parameter.mKind == Kind::eCurve ? 1u : 4u };
                    ParticleCurve curve{};

                    // Each key is [ time, value... ].
                    for ( const auto &key: field ) {
                        if ( !key.IsSequence() || key.size() != 1 + components ) {
                            MKT_THROW_RUNTIME_ERROR( string::Format( "Particle curve '{}' has a malformed key.", parameter.mKey ).c_str() );
                        }

                        float4 value{};

                        for ( usize component{}; component < components; ++component ) {
                            value[static_cast<i32>( component )] = key[1 + component].as<f32>();
                        }

                        curve.AddKey( key[0].as<f32>(), value );
                    }

                    target.mCurve = curve;
                    break;
                }
            }
        }

        module.Sanitize();
        return module;
    }

    // =================================================
    // Random stream
    // =================================================

    auto ParticleRandom::Next() -> f32 {
        // xorshift32 ( Marsaglia ); the top 24 bits give a uniform float in [0, 1).
        static constexpr f32 kToUnit{ 1.0f / 16777216.0f };

        mState ^= mState << 13;
        mState ^= mState >> 17;
        mState ^= mState << 5;

        return static_cast<f32>( mState >> 8 ) * kToUnit;
    }

    auto ParticleRandom::Signed() -> f32 {
        return Next() * 2.0f - 1.0f;
    }

    // =================================================
    // CPU evaluation
    // =================================================

    // Uniform unit vector: z uniform in [-1, 1] and the azimuth uniform give equal area per
    // band ( Archimedes' hat-box theorem ).
    static auto RandomUnitVector( ParticleRandom &random ) -> float3 {
        const f32 z{ random.Signed() };
        const f32 phi{ random.Next() * glm::two_pi<f32>() };
        const f32 radial{ glm::sqrt( glm::max( 0.0f, 1.0f - z * z ) ) };

        return float3{ radial * glm::cos( phi ), z, radial * glm::sin( phi ) };
    }

    static auto SampleShape( const ParticleModule &module, ParticleRandom &random ) -> float3 {
        using P = ShapeLocationParameters;

        const auto radius{ module.GetFloat( P::kRadius ) };
        const bool surface{ module.GetBool( P::kSurfaceOnly ) };

        switch ( static_cast<ParticleShape>( module.GetOption( P::kShape ) ) ) {
            case ParticleShape::ePoint:
                return float3{ 0.0f };

            case ParticleShape::eSphere: {
                // Volume density is uniform when the radius goes with the cube root.
                const auto direction{ RandomUnitVector( random ) };
                return direction * ( surface ? radius : radius * std::cbrt( random.Next() ) );
            }

            case ParticleShape::eBox: {
                const auto extent{ module.GetFloat3( P::kExtent ) };
                float3 position{ random.Signed(), random.Signed(), random.Signed() };

                if ( surface ) {
                    // Pick a face with probability proportional to its area, then push to it.
                    const float3 area{ extent.y * extent.z, extent.x * extent.z, extent.x * extent.y };
                    const auto pick{ random.Next() * ( area.x + area.y + area.z ) };
                    const i32 axis{ pick < area.x ? 0 : pick < area.x + area.y ? 1 : 2 };
                    position[axis] = random.Next() < 0.5f ? -1.0f : 1.0f;
                }

                return position * extent;
            }

            case ParticleShape::eDisk: {
                // In the emitter's XZ plane; the square root makes the area density uniform.
                const f32 angle{ random.Next() * glm::two_pi<f32>() };
                const f32 distance{ surface ? radius : radius * glm::sqrt( random.Next() ) };

                return float3{ glm::cos( angle ) * distance, 0.0f, glm::sin( angle ) * distance };
            }
        }

        return float3{ 0.0f };
    }

    static auto NormalizeOr( const float3 &value, const float3 &fallback ) -> float3 {
        static constexpr f32 kMinimumLength{ 0.0001f };

        const auto length{ glm::length( value ) };
        return length > kMinimumLength ? value / length : fallback;
    }

    // A direction uniformly distributed over the spherical cap of half-angle coneAngle around
    // axis: cos(theta) uniform in [cos(angle), 1] gives equal area per band.
    static auto SampleCone( const float3 &axis, f32 coneDegrees, ParticleRandom &random ) -> float3 {
        static constexpr f32 kNearlyVertical{ 0.99f };

        const auto helper{ glm::abs( axis.y ) < kNearlyVertical ? float3{ 0, 1, 0 } : float3{ 1, 0, 0 } };
        const auto tangent{ glm::normalize( glm::cross( axis, helper ) ) };
        const auto bitangent{ glm::cross( axis, tangent ) };

        const f32 azimuth{ random.Next() * glm::two_pi<f32>() };
        const f32 cosTheta{ glm::mix( glm::cos( glm::radians( coneDegrees ) ), 1.0f, random.Next() ) };
        const f32 sinTheta{ glm::sqrt( glm::max( 0.0f, 1.0f - cosTheta * cosTheta ) ) };

        return axis * cosTheta + ( tangent * glm::cos( azimuth ) + bitangent * glm::sin( azimuth ) ) * sinTheta;
    }

    static auto Vary( f32 value, f32 variation, ParticleRandom &random ) -> f32 {
        return value * ( 1.0f + random.Signed() * variation );
    }

    auto EvaluateParticleSpawnModule( const ParticleModule &module, ParticleSpawnState &state, ParticleRandom &random ) -> void {
        auto &particle{ state.mParticle };

        switch ( module.mType ) {
            case ParticleModuleType::eShapeLocation:
                state.mLocalPosition = SampleShape( module, random );
                break;

            case ParticleModuleType::eMeshLocation: {
                using P = MeshLocationParameters;

                // Without a mesh the particle stays where the modules before put it.
                if ( state.mMesh && state.mMesh->IsValid() ) {
                    const auto point{ state.mMesh->Sample( static_cast<ParticleMeshSource>( module.GetOption( P::kSource ) ), random ) };
                    state.mLocalNormal = point.mNormal;
                    state.mLocalPosition = point.mPosition + point.mNormal * module.GetFloat( P::kOffset );
                }
                break;
            }

            case ParticleModuleType::eWaterCrests: {
                state.mIsBorn = state.mMesh && !state.mMesh->mCrests.empty();

                if ( state.mIsBorn ) {
                    const auto &crests{ state.mMesh->mCrests };
                    const auto &crest{ crests[eastl::min( static_cast<usize>( random.Next() * static_cast<f32>( crests.size() ) ), crests.size() - 1 )] };
                    state.mLocalPosition = crest.mPosition;
                    state.mLocalNormal = crest.mNormal;
                }
                break;
            }

            case ParticleModuleType::eInitialVelocity: {
                using P = InitialVelocityParameters;

                const auto axis{ NormalizeOr( module.GetFloat3( P::kDirection ), float3{ 0, 1, 0 } ) };
                const auto mode{ static_cast<ParticleVelocityMode>( module.GetOption( P::kMode ) ) };

                state.mLocalDirection = mode == ParticleVelocityMode::eRadial
                                            ? NormalizeOr( state.mLocalPosition, axis )
                                            : SampleCone( mode == ParticleVelocityMode::eNormal ? NormalizeOr( state.mLocalNormal, axis ) : axis, module.GetFloat( P::kConeAngle ), random );
                state.mSpeed = Vary( module.GetFloat( P::kSpeed ), module.GetFloat( P::kSpeedVariation ), random );
                break;
            }

            case ParticleModuleType::eInitialLifetime: {
                using P = InitialLifetimeParameters;
                particle.mLifetime = glm::max( kMinLifetime, Vary( module.GetFloat( P::kLifetime ), module.GetFloat( P::kVariation ), random ) );
                break;
            }

            case ParticleModuleType::eInitialSize: {
                using P = InitialSizeParameters;
                particle.mBaseSize = glm::max( 0.0f, Vary( module.GetFloat( P::kSize ), module.GetFloat( P::kVariation ), random ) );
                particle.mSize = particle.mBaseSize;
                break;
            }

            case ParticleModuleType::eInitialColor:
                particle.mBaseColor = module.GetColor( InitialColorParameters::kColor );
                particle.mColor = particle.mBaseColor;
                break;

            case ParticleModuleType::eInitialRotation: {
                using P = InitialRotationParameters;
                particle.mRotation = glm::radians( glm::mix( module.GetFloat( P::kMinimum ), module.GetFloat( P::kMaximum ), random.Next() ) );
                break;
            }

            default:
                break;
        }
    }

    auto EvaluateParticleUpdateModule( const ParticleModule &module, Particle &particle, f32 timeStep ) -> void {
        switch ( module.mType ) {
            case ParticleModuleType::eAcceleration:
                particle.mVelocity += module.GetFloat3( AccelerationParameters::kAcceleration ) * timeStep;
                break;

            case ParticleModuleType::eDrag:
                // Exact solution of dv/dt = -drag * v over the step: no overshoot at large drag.
                particle.mVelocity *= glm::exp( -module.GetFloat( DragParameters::kDrag ) * timeStep );
                break;

            case ParticleModuleType::eSizeOverLife:
                particle.mSize = module.GetCurve( SizeOverLifeParameters::kSize ).Evaluate( particle.GetNormalizedAge() ).x;
                break;

            case ParticleModuleType::eColorOverLife:
                particle.mColor = module.GetCurve( ColorOverLifeParameters::kColor ).Evaluate( particle.GetNormalizedAge() );
                break;

            case ParticleModuleType::eAlphaFade: {
                using P = AlphaFadeParameters;

                // Smoothstep ramps over the first and last fractions of the life.
                const auto age{ particle.GetNormalizedAge() };
                const auto fadeIn{ module.GetFloat( P::kFadeIn ) };
                const auto fadeOut{ module.GetFloat( P::kFadeOut ) };
                const auto rise{ fadeIn > 0.0f ? glm::smoothstep( 0.0f, fadeIn, age ) : 1.0f };
                const auto fall{ fadeOut > 0.0f ? 1.0f - glm::smoothstep( 1.0f - fadeOut, 1.0f, age ) : 1.0f };

                particle.mColor.a *= rise * fall;
                break;
            }

            case ParticleModuleType::eRotationRate:
                particle.mRotation += module.GetFloat( RotationRateParameters::kSpeed ) * timeStep;
                break;

            // Depth collision needs the GPU's copy of the depth buffer ( ParticleSimulate_Comp );
            // CPU emitters ignore it.
            case ParticleModuleType::eCollision:
                break;

            default:
                break;
        }
    }

}// namespace mikoto::particles
