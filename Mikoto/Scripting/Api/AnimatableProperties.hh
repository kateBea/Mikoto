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


#ifndef MIKOTO_SCRIPTING_API_ANIMATABLE_PROPERTIES_HH
#define MIKOTO_SCRIPTING_API_ANIMATABLE_PROPERTIES_HH

#include <type_traits>

#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <glm/common.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class Actor;
}

namespace mikoto::scripting::api {

    /** What the values of a property are, which decides whether it has any in between. */
    enum class AnimatableKind : core::u8 {
        eNumber,
        eWhole,
        eSwitch,
        eChoice,
        eVector,
        eColor,
    };

    /** A property of a component that time can move, such as Light.Intensity. The list comes from
     * ScriptApi.yaml, so what scripts can set, sequences and tweens can animate. Reading and writing
     * need a ScriptContext::Scope, and throw where the script call would, such as the range of a
     * directional light.
     *
     * Besides those there are values the user has named. Their names say what they are, because only
     * the actor knows more:
     *   ParticleSystem[Rate].Number                          a user parameter of its particle effect
     *   Renderer[Glow].Color                                 a parameter of its material's graph
     *   MaterialParameters[Assets/Wet.mpc/Amount].Number     an entry of a collection that graph reads
     *   Behaviour[Door/Speed].Number                         a public field of one of its scripts
     */
    struct AnimatableProperty {
        core::cstr mName{};
        core::cstr mComponent{};
        core::cstr mProperty{};
        AnimatableKind mKind{};
        core::u32 mChannels{ 1 };
        eastl::span<const core::cstr> mChoices{}; /**< of eChoice, by value */

        /** Of a value the user has named: the script's class or the collection's file, where it has one. */
        core::cstr mOwner{ "" };

        auto ( *mExists )( const AnimatableProperty &, scene::Actor & ) -> bool{};
        auto ( *mRead )( const AnimatableProperty &, scene::Actor & ) -> core::float4{};
        auto ( *mWrite )( const AnimatableProperty &, scene::Actor &, const core::float4 & ) -> void{};

        /** Whether there is anything between two values: a number, but no switch. */
        MKT_NODISCARD constexpr auto IsContinuous() const -> bool {
            return mKind == AnimatableKind::eNumber || mKind == AnimatableKind::eVector || mKind == AnimatableKind::eColor;
        }
    };

    MKT_NODISCARD auto GetAnimatableProperties() -> eastl::span<const AnimatableProperty>;

    /** Null for a name no component has. What it finds stays where it is. */
    MKT_NODISCARD auto FindAnimatableProperty( eastl::string_view name ) -> const AnimatableProperty *;

    /** The values the user has named that @p actor has: those of its particles, material and scripts. */
    MKT_NODISCARD auto CollectNamedProperties( scene::Actor &actor ) -> eastl::vector<const AnimatableProperty *>;

    /** Reads the property, or gives false where the actor has none now. */
    MKT_NODISCARD auto TryRead( const AnimatableProperty &property, scene::Actor &actor, core::float4 &value ) -> bool;

    /** False where the actor has no such property now. */
    auto TryWrite( const AnimatableProperty &property, scene::Actor &actor, const core::float4 &value ) -> bool;

    template<typename Value>
    MKT_NODISCARD auto ToChannels( const Value &value ) -> core::float4 {
        if constexpr ( std::is_same_v<Value, core::float2> ) {
            return { value, 0.0f, 0.0f };
        }
        else if constexpr ( std::is_same_v<Value, core::float3> ) {
            return { value, 0.0f };
        }
        else if constexpr ( std::is_same_v<Value, core::float4> ) {
            return value;
        }
        else {
            return { static_cast<core::f32>( value ), 0.0f, 0.0f, 0.0f };
        }
    }

    template<typename Value>
    MKT_NODISCARD auto FromChannels( const core::float4 &value ) -> Value {
        if constexpr ( std::is_same_v<Value, core::float2> || std::is_same_v<Value, core::float3> || std::is_same_v<Value, core::float4> ) {
            return Value{ value };
        }
        else if constexpr ( std::is_same_v<Value, bool> ) {
            return value.x >= 0.5f;
        }
        else if constexpr ( std::is_floating_point_v<Value> ) {
            return static_cast<Value>( value.x );
        }
        else if constexpr ( std::is_same_v<Value, core::i32> ) {
            return static_cast<Value>( glm::round( value.x ) );
        }
        else {
            // Unsigned numbers and choices.
            return static_cast<Value>( static_cast<core::u32>( glm::max( glm::round( value.x ), 0.0f ) ) );
        }
    }

}// namespace mikoto::scripting::api

#endif// MIKOTO_SCRIPTING_API_ANIMATABLE_PROPERTIES_HH
