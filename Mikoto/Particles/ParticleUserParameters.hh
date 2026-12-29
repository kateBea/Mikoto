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

// =================================================
// User parameters
//
// The values an effect exposes ( Niagara's user parameters ): a name, a kind, a default and
// an optional range. A module parameter of the same kind can link to one and then takes its
// value from there; a component overrides them by name. Links are resolved into plain module
// values before anything simulates ( ParticleEffect::ResolveEmitters ), so neither the CPU
// evaluators nor the GPU parameter blocks know about them.
// =================================================

#ifndef MIKOTO_PARTICLES_PARTICLE_USER_PARAMETERS_HH
#define MIKOTO_PARTICLES_PARTICLE_USER_PARAMETERS_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Particles/ParticleModules.hh>

namespace mikoto::particles {

    /** A value of an effect that each actor, or a script, can set. */
    struct ParticleUserParameter {
        eastl::string mName{};
        ParticleParameterKind mKind{ ParticleParameterKind::eFloat };
        core::float4 mDefault{};

        /** Numbers and vectors stay within the range, when there is one; colours never go below zero. */
        bool mHasRange{};
        core::f32 mMin{};
        core::f32 mMax{ 1.0f };

        /** Orders the range and clamps the default to it. */
        auto Sanitize() -> void;

        auto Serialize( yaml::Emitter &out ) const -> void;

        /** @p value as this parameter can hold it: whole for integers, within the range. */
        MKT_NODISCARD auto Clamp( core::float4 value ) const -> core::float4;

        auto operator==( const ParticleUserParameter &other ) const -> bool = default;

        /** Throws on a missing name or an unknown kind. */
        MKT_NODISCARD static auto Deserialize( const yaml::Node &node ) -> ParticleUserParameter;
    };

    /** A component's own value for a user parameter. */
    struct ParticleParameterOverride {
        eastl::string mName{};
        core::float4 mValue{};

        auto operator==( const ParticleParameterOverride &other ) const -> bool = default;
    };

    /** The kinds a user parameter can have: everything but curves and enumerations. */
    MKT_NODISCARD auto GetUserParameterKinds() -> eastl::span<const ParticleParameterKind>;

    MKT_NODISCARD auto IsUserParameterKind( ParticleParameterKind kind ) -> bool;

    /** Key in files, and the suffix of the editor label ( "particle_kind_<key>" ). */
    MKT_NODISCARD auto GetUserParameterKindKey( ParticleParameterKind kind ) -> core::cstr;

}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_PARTICLE_USER_PARAMETERS_HH
