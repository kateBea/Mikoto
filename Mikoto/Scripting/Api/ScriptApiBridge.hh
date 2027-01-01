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

#ifndef MIKOTO_SCRIPTING_API_SCRIPT_API_BRIDGE_HH
#define MIKOTO_SCRIPTING_API_SCRIPT_API_BRIDGE_HH

#include <cstdint>
#include <exception>

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Exception.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "MikotoScriptAbi.g.hh"

namespace mikoto::scene {
    class Actor;
}

namespace mikoto::scripting::api {

    // Conversions between the ABI's value structs and the engine's glm types. The generated
    // thunks and Lua bindings pick them by type; a new value type in ScriptApi.yaml adds a pair.

    MKT_NODISCARD inline auto FromAbi( const abi::Vector2 &value ) -> core::float2 {
        return { value.mX, value.mY };
    }

    MKT_NODISCARD inline auto FromAbi( const abi::Vector3 &value ) -> core::float3 {
        return { value.mX, value.mY, value.mZ };
    }

    MKT_NODISCARD inline auto FromAbi( const abi::Vector4 &value ) -> core::float4 {
        return { value.mX, value.mY, value.mZ, value.mW };
    }

    /** glm's quaternion constructor takes w first. */
    MKT_NODISCARD inline auto FromAbi( const abi::Quaternion &value ) -> core::quat {
        return { value.mW, value.mX, value.mY, value.mZ };
    }

    MKT_NODISCARD inline auto FromAbi( const abi::Color &value ) -> core::float4 {
        return { value.mR, value.mG, value.mB, value.mA };
    }

    inline auto ToAbi( const core::float2 &value, abi::Vector2 &result ) -> void {
        result = { .mX = value.x, .mY = value.y };
    }

    inline auto ToAbi( const core::float3 &value, abi::Vector3 &result ) -> void {
        result = { .mX = value.x, .mY = value.y, .mZ = value.z };
    }

    inline auto ToAbi( const core::float4 &value, abi::Vector4 &result ) -> void {
        result = { .mX = value.x, .mY = value.y, .mZ = value.z, .mW = value.w };
    }

    inline auto ToAbi( const core::quat &value, abi::Quaternion &result ) -> void {
        result = { .mX = value.x, .mY = value.y, .mZ = value.z, .mW = value.w };
    }

    inline auto ToAbi( const core::float4 &value, abi::Color &result ) -> void {
        result = { .mR = value.r, .mG = value.g, .mB = value.b, .mA = value.a };
    }

    /**
     * Records ( RaycastHit, Collision ) have no engine type: the engine fills the ABI struct,
     * which passes through unchanged.
     */
    template<typename Abi>
    inline auto ToAbi( const Abi &value, Abi &result ) -> void {
        result = value;
    }

    /** A UTF-8 argument as a view; a null pointer is an empty string. */
    MKT_NODISCARD inline auto ToView( const char *text ) -> eastl::string_view {
        return text ? eastl::string_view{ text } : eastl::string_view{};
    }

    /** Copies @p text into the caller's buffer, NUL-terminated and cut to fit. @p length gets the
     * full length, so a caller whose buffer was too small calls again with a larger one.
     */
    auto CopyString( const eastl::string &text, char *buffer, std::uint32_t capacity, std::uint32_t *length ) -> void;

    /** A memory argument. */
    MKT_NODISCARD inline auto ToBytes( const void *data, std::uint32_t size ) -> eastl::span<const core::ubyte> {
        return { static_cast<const core::ubyte *>( data ), data ? size : 0u };
    }

    /** Copies @p bytes into the caller's buffer, cut to fit. @p length gets the full size, so a caller asks first with
     * no buffer. */
    auto CopyBytes( const eastl::vector<core::ubyte> &bytes, void *buffer, std::uint32_t capacity, std::uint32_t *length ) -> void;

    /** Copies references to @p actors into @p buffer up to @p capacity and reports the full
     * count, so a caller with too small a buffer can call again.
     */
    auto CopyList( const eastl::vector<scene::Actor *> &actors, abi::ActorRef *buffer, std::uint32_t capacity, std::uint32_t *count ) -> void;

    /** The same for a list of values. */
    template<typename Engine, typename Abi>
    auto CopyList( const eastl::vector<Engine> &values, Abi *buffer, std::uint32_t capacity, std::uint32_t *count ) -> void {
        *count = static_cast<std::uint32_t>( values.size() );

        for ( std::uint32_t index{}; buffer != nullptr && index < *count && index < capacity; ++index ) {
            ToAbi( values[index], buffer[index] );
        }
    }

    /** An enum argument, checked against its value count. */
    template<typename Enum>
    MKT_NODISCARD auto ToEnum( std::uint32_t value, core::u32 count ) -> Enum {
        if ( value >= count ) {
            MKT_THROW_RUNTIME_ERROR( "an enum argument is out of range" );
        }

        return static_cast<Enum>( value );
    }

    /** The actor @p reference names, or nullptr when it is null or gone. */
    MKT_NODISCARD auto ResolveOptional( const abi::ActorRef *reference ) -> scene::Actor *;

    /** The actor @p reference names; throws when it is gone ( Lua's error ). */
    MKT_NODISCARD auto RequireActor( const abi::ActorRef &reference ) -> scene::Actor &;

    /** A reference to @p actor in the world whose scripts are running; zeros for nullptr. */
    MKT_NODISCARD auto MakeRef( const scene::Actor *actor ) -> abi::ActorRef;

    /** Logs a refused call once per message and returns kFailed. */
    auto ReportFailure( const char *member, const char *message ) -> std::int32_t;

    /** Runs @p body for a call without an object; an exception becomes kFailed and a message. */
    template<typename Body>
    auto Invoke( const char *member, Body &&body ) -> std::int32_t {
        try {
            body();
            return abi::kOk;
        } catch ( const std::exception &error ) {
            return ReportFailure( member, error.what() );
        }
    }

    /** As Invoke, for a call on the object @p self: kMissingObject when its actor is gone. */
    template<typename Body>
    auto InvokeOn( const char *member, const abi::ActorRef *self, Body &&body ) -> std::int32_t {
        auto *actor{ ResolveOptional( self ) };

        if ( actor == nullptr ) {
            return abi::kMissingObject;
        }

        return Invoke( member, [&] { body( *actor ); } );
    }

}// namespace mikoto::scripting::api

#endif// MIKOTO_SCRIPTING_API_SCRIPT_API_BRIDGE_HH
