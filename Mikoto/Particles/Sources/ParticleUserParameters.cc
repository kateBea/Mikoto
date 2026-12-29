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

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Particles/ParticleUserParameters.hh>

namespace mikoto::particles {

    using namespace mikoto::core;

    using Kind = ParticleParameterKind;

    struct UserParameterKind {
        Kind mKind{};
        core::cstr mKey{};
    };

    static constexpr UserParameterKind kKindKeys[]{
        { Kind::eFloat, "float" },
        { Kind::eInteger, "integer" },
        { Kind::eBool, "bool" },
        { Kind::eFloat3, "vector" },
        { Kind::eColor, "color" },
    };

    static constexpr Kind kKinds[]{ Kind::eFloat, Kind::eInteger, Kind::eBool, Kind::eFloat3, Kind::eColor };

    auto GetUserParameterKinds() -> eastl::span<const Kind> {
        return kKinds;
    }

    auto IsUserParameterKind( Kind kind ) -> bool {
        return eastl::find( eastl::begin( kKinds ), eastl::end( kKinds ), kind ) != eastl::end( kKinds );
    }

    auto GetUserParameterKindKey( Kind kind ) -> core::cstr {
        for ( const auto &entry: kKindKeys ) {
            if ( entry.mKind == kind ) {
                return entry.mKey;
            }
        }

        MKT_THROW_INVALID_ARGUMENT( "Curves and options cannot be particle user parameters." );
    }

    auto ParticleUserParameter::Clamp( float4 value ) const -> float4 {
        const auto limit{ [this]( f32 number ) { return mHasRange ? glm::clamp( number, mMin, mMax ) : number; } };

        switch ( mKind ) {
            case Kind::eFloat:
                return { limit( value.x ), 0.0f, 0.0f, 0.0f };
            case Kind::eInteger:
                return { std::round( limit( value.x ) ), 0.0f, 0.0f, 0.0f };
            case Kind::eBool:
                return { value.x != 0.0f ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
            case Kind::eFloat3:
                return { limit( value.x ), limit( value.y ), limit( value.z ), 0.0f };
            case Kind::eColor:
                return { glm::max( float3{ value }, float3{ 0.0f } ), glm::clamp( value.a, 0.0f, 1.0f ) };
            default:
                return value;
        }
    }

    auto ParticleUserParameter::Sanitize() -> void {
        if ( mMin > mMax ) {
            eastl::swap( mMin, mMax );
        }

        mDefault = Clamp( mDefault );
    }

    auto ParticleUserParameter::Serialize( yaml::Emitter &out ) const -> void {
        out << yaml::kBeginMap;
        out << yaml::kKey << "Name" << yaml::kValue << mName.c_str();
        out << yaml::kKey << "Kind" << yaml::kValue << GetUserParameterKindKey( mKind );
        out << yaml::kKey << "Default" << yaml::kValue;
        WriteParticleValue( out, mKind, mDefault );

        if ( mHasRange ) {
            out << yaml::kKey << "Range" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << mMin << mMax << yaml::kEndSequence;
        }

        out << yaml::kEndMap;
    }

    auto ParticleUserParameter::Deserialize( const yaml::Node &node ) -> ParticleUserParameter {
        if ( !node.IsMap() || !node["Name"] || !node["Kind"] ) {
            MKT_THROW_RUNTIME_ERROR( "A particle user parameter needs a name and a kind." );
        }

        ParticleUserParameter parameter{ .mName = node["Name"].as<std::string>().c_str() };

        const auto kind{ node["Kind"].as<std::string>() };
        const auto found{ eastl::find_if( eastl::begin( kKindKeys ), eastl::end( kKindKeys ), [&kind]( const UserParameterKind &entry ) { return kind == entry.mKey; } ) };

        if ( found == eastl::end( kKindKeys ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Unknown kind '{}' for particle user parameter '{}'.", kind.c_str(), parameter.mName ).c_str() );
        }

        parameter.mKind = found->mKind;

        if ( const auto value{ node["Default"] } ) {
            parameter.mDefault = ReadParticleValue( value, parameter.mKind, parameter.mName.c_str() );
        }

        if ( const auto range{ node["Range"] }; range && range.IsSequence() && range.size() == 2 ) {
            parameter.mHasRange = true;
            parameter.mMin = range[0].as<f32>();
            parameter.mMax = range[1].as<f32>();
        }

        parameter.Sanitize();
        return parameter;
    }

}// namespace mikoto::particles
