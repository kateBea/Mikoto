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

// Lua's maths: the same names and results as C#'s value types ( Scripting/Dotnet/Api ), computed
// with glm on the engine side. Euler angles use Mikoto's Y * X * Z degrees, as everywhere.

#include <fmt/format.h>

#include <EASTL/array.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/vector_angle.hpp>

#include <Math/Math.hh>

#include <Scripting/Api/LuaScriptApi.hh>
#include <Scripting/Api/ScriptApiBridge.hh>

#include "LuaScriptApi.g.hh"

namespace mikoto::scripting::api {

    using V2 = abi::Vector2;
    using V3 = abi::Vector3;
    using V4 = abi::Vector4;
    using Q = abi::Quaternion;
    using C = abi::Color;

    // As C#'s Mathf: lengths below this are zero; squared distances below this compare equal.
    static constexpr core::f32 kEpsilon{ 1.0e-6f };
    static constexpr core::f32 kComparisonEpsilon{ 1.0e-10f };
    static constexpr core::f32 kQuaternionEqualDot{ 0.999999f };

    // SmoothDamp's approximation of exp( -x ) ( Game Programming Gems 4, 1.10 ), as C#.
    static constexpr core::f32 kDampLinear{ 0.48f };
    static constexpr core::f32 kDampSquare{ 0.235f };

    static constexpr core::float3 kUp{ 0.0f, 1.0f, 0.0f };

    // The argument at @p index as the engine's type.
    template<typename Abi>
    static auto In( lua_State *lua, int index ) {
        return FromAbi( Check<Abi>( lua, index ) );
    }

    static auto Number( lua_State *lua, int index ) -> core::f32 {
        return Check<core::f32>( lua, index );
    }

    template<typename Abi, typename Engine>
    static auto Out( lua_State *lua, const Engine &value ) -> int {
        return Push( lua, ToLuaValue<Abi>( value ) );
    }

    static auto Unit( const auto &value ) {
        return glm::length( value ) > kEpsilon ? glm::normalize( value ) : std::decay_t<decltype( value )>{ 0.0f };
    }

    static auto SmoothDamp( core::f32 current, core::f32 target, core::f32 &velocity, core::f32 smoothTime, core::f32 deltaTime ) -> core::f32 {
        smoothTime = glm::max( kEpsilon, smoothTime );
        const auto omega{ 2.0f / smoothTime };
        const auto x{ omega * deltaTime };
        const auto decay{ 1.0f / ( 1.0f + x + kDampLinear * x * x + kDampSquare * x * x * x ) };
        const auto change{ current - target };
        const auto temp{ ( velocity + omega * change ) * deltaTime };
        velocity = ( velocity - omega * temp ) * decay;
        auto result{ target + ( change + temp ) * decay };

        if ( ( target - current > 0.0f ) == ( result > target ) ) {
            result = target;
            velocity = 0.0f;
        }

        return result;
    }

    // ---- Shared by the vector types.

    template<typename Abi>
    static auto Dot( lua_State *lua ) -> int {
        return Push( lua, glm::dot( In<Abi>( lua, 1 ), In<Abi>( lua, 2 ) ) );
    }

    template<typename Abi>
    static auto Distance( lua_State *lua ) -> int {
        return Push( lua, glm::distance( In<Abi>( lua, 1 ), In<Abi>( lua, 2 ) ) );
    }

    template<typename Abi>
    static auto Lerp( lua_State *lua ) -> int {
        return Out<Abi>( lua, glm::mix( In<Abi>( lua, 1 ), In<Abi>( lua, 2 ), glm::clamp( Number( lua, 3 ), 0.0f, 1.0f ) ) );
    }

    template<typename Abi>
    static auto LerpUnclamped( lua_State *lua ) -> int {
        return Out<Abi>( lua, glm::mix( In<Abi>( lua, 1 ), In<Abi>( lua, 2 ), Number( lua, 3 ) ) );
    }

    template<typename Abi>
    static auto Scale( lua_State *lua ) -> int {
        return Out<Abi>( lua, In<Abi>( lua, 1 ) * In<Abi>( lua, 2 ) );
    }

    template<typename Abi>
    static auto Add( lua_State *lua ) -> int {
        return Out<Abi>( lua, In<Abi>( lua, 1 ) + In<Abi>( lua, 2 ) );
    }

    template<typename Abi>
    static auto Subtract( lua_State *lua ) -> int {
        return Out<Abi>( lua, In<Abi>( lua, 1 ) - In<Abi>( lua, 2 ) );
    }

    template<typename Abi>
    static auto Negate( lua_State *lua ) -> int {
        return Out<Abi>( lua, -In<Abi>( lua, 1 ) );
    }

    template<typename Abi>
    static auto Divide( lua_State *lua ) -> int {
        return Out<Abi>( lua, In<Abi>( lua, 1 ) / Number( lua, 2 ) );
    }

    // By a number on either side.
    template<typename Abi>
    static auto Multiply( lua_State *lua ) -> int {
        return lua_isnumber( lua, 1 ) ? Out<Abi>( lua, Number( lua, 1 ) * In<Abi>( lua, 2 ) ) : Out<Abi>( lua, In<Abi>( lua, 1 ) * Number( lua, 2 ) );
    }

    template<typename Abi>
    static auto Equal( lua_State *lua ) -> int {
        const auto difference{ In<Abi>( lua, 1 ) - In<Abi>( lua, 2 ) };
        return Push( lua, glm::dot( difference, difference ) < kComparisonEpsilon );
    }

    template<typename Abi>
    static constexpr eastl::array kVectorFunctions{
        LuaFunction{ "Dot", &Dot<Abi> },
        LuaFunction{ "Distance", &Distance<Abi> },
        LuaFunction{ "Lerp", &Lerp<Abi> },
        LuaFunction{ "LerpUnclamped", &LerpUnclamped<Abi> },
        LuaFunction{ "Scale", &Scale<Abi> },
    };

    template<typename Abi>
    static constexpr eastl::array kVectorOperators{
        LuaFunction{ "__add", &Add<Abi> },
        LuaFunction{ "__sub", &Subtract<Abi> },
        LuaFunction{ "__unm", &Negate<Abi> },
        LuaFunction{ "__div", &Divide<Abi> },
        LuaFunction{ "__mul", &Multiply<Abi> },
        LuaFunction{ "__eq", &Equal<Abi> },
    };

    // The table below the metatable gets the functions and constants, the metatable the operators.
    struct Constant {
        const char *mName{};
        abi::Vector4 mValue{};
    };

    static auto AddFunctions( lua_State *lua, eastl::span<const LuaFunction> functions ) -> void {
        lua_pushvalue( lua, -2 );
        AddLuaFunctions( lua, functions );
        lua_pop( lua, 1 );
    }

    template<typename Abi>
    static auto AddConstant( lua_State *lua, const char *name, const Abi &value ) -> void {
        Push( lua, value );
        lua_setfield( lua, -3, name );
    }

    // ---- What the generated __index asks for besides the fields.

    auto IndexLuaVector( lua_State *lua, int atom, const V2 &value ) -> int {
        switch ( static_cast<LuaAtom>( atom ) ) {
            case LuaAtom::eMagnitude: return Push( lua, glm::length( FromAbi( value ) ) );
            case LuaAtom::eSqrMagnitude: return Push( lua, glm::dot( FromAbi( value ), FromAbi( value ) ) );
            case LuaAtom::eNormalized: return Out<V2>( lua, Unit( FromAbi( value ) ) );
            default: return 0;
        }
    }

    auto IndexLuaVector( lua_State *lua, int atom, const V3 &value ) -> int {
        switch ( static_cast<LuaAtom>( atom ) ) {
            case LuaAtom::eMagnitude: return Push( lua, glm::length( FromAbi( value ) ) );
            case LuaAtom::eSqrMagnitude: return Push( lua, glm::dot( FromAbi( value ), FromAbi( value ) ) );
            case LuaAtom::eNormalized: return Out<V3>( lua, Unit( FromAbi( value ) ) );
            default: return 0;
        }
    }

    auto IndexLuaVector( lua_State *lua, int atom, const V4 &value ) -> int {
        switch ( static_cast<LuaAtom>( atom ) ) {
            case LuaAtom::eMagnitude: return Push( lua, glm::length( FromAbi( value ) ) );
            case LuaAtom::eSqrMagnitude: return Push( lua, glm::dot( FromAbi( value ), FromAbi( value ) ) );
            case LuaAtom::eNormalized: return Out<V4>( lua, Unit( FromAbi( value ) ) );
            default: return 0;
        }
    }

    auto IndexLuaVector( lua_State *lua, int atom, const Q &value ) -> int {
        switch ( static_cast<LuaAtom>( atom ) ) {
            case LuaAtom::eEulerAngles: return Out<V3>( lua, math::EntityRotationDegrees( glm::mat4_cast( FromAbi( value ) ) ) );
            case LuaAtom::eNormalized: return Out<Q>( lua, glm::normalize( FromAbi( value ) ) );
            default: return 0;
        }
    }

    auto IndexLuaVector( lua_State *, int, const C & ) -> int {
        return 0;
    }

    // ---- Vector2, Vector3, Vector4.

    auto ExtendLuaVector2( lua_State *lua ) -> void {
        AddFunctions( lua, kVectorFunctions<V2> );
        AddLuaFunctions( lua, kVectorOperators<V2> );
        AddConstant( lua, "Zero", V2{} );
        AddConstant( lua, "One", V2{ 1.0f, 1.0f } );
        AddConstant( lua, "Up", V2{ 0.0f, 1.0f } );
        AddConstant( lua, "Right", V2{ 1.0f, 0.0f } );

        static constexpr LuaFunction kText{ "__tostring", []( lua_State *state ) {
            const auto value{ Check<V2>( state, 1 ) };
            return Push( state, fmt::format( "({:.3g}, {:.3g})", value.mX, value.mY ) );
        } };
        AddLuaFunctions( lua, { &kText, 1 } );
    }

    static auto ClampMagnitude( lua_State *lua ) -> int {
        const auto vector{ In<V3>( lua, 1 ) };
        const auto longest{ Number( lua, 2 ) };
        return Out<V3>( lua, glm::length( vector ) > longest ? Unit( vector ) * longest : vector );
    }

    static auto Project( const core::float3 &vector, const core::float3 &normal ) -> core::float3 {
        return normal * ( glm::dot( vector, normal ) / glm::max( glm::dot( normal, normal ), kEpsilon ) );
    }

    static auto VectorAngle( lua_State *lua ) -> int {
        const auto cosine{ glm::dot( Unit( In<V3>( lua, 1 ) ), Unit( In<V3>( lua, 2 ) ) ) };
        return Push( lua, glm::degrees( glm::acos( glm::clamp( cosine, -1.0f, 1.0f ) ) ) );
    }

    static auto MoveVectorTowards( lua_State *lua ) -> int {
        const auto current{ In<V3>( lua, 1 ) };
        const auto target{ In<V3>( lua, 2 ) };
        const auto step{ Number( lua, 3 ) };
        const auto distance{ glm::distance( current, target ) };
        return Out<V3>( lua, distance <= step || distance < kEpsilon ? target : current + ( target - current ) / distance * step );
    }

    // Lua has no ref parameters: SmoothDamp returns the value and the new velocity.
    static auto SmoothDampVector( lua_State *lua ) -> int {
        const auto current{ In<V3>( lua, 1 ) };
        const auto target{ In<V3>( lua, 2 ) };
        auto velocity{ In<V3>( lua, 3 ) };
        const auto smoothTime{ Number( lua, 4 ) };
        const auto deltaTime{ Number( lua, 5 ) };
        core::float3 result{};

        for ( int axis{}; axis < 3; ++axis ) {
            result[axis] = SmoothDamp( current[axis], target[axis], velocity[axis], smoothTime, deltaTime );
        }

        return Out<V3>( lua, result ) + Out<V3>( lua, velocity );
    }

    static constexpr eastl::array kVector3Functions{
        LuaFunction{ "Cross", []( lua_State *lua ) { return Out<V3>( lua, glm::cross( In<V3>( lua, 1 ), In<V3>( lua, 2 ) ) ); } },
        LuaFunction{ "Reflect", []( lua_State *lua ) { return Out<V3>( lua, glm::reflect( In<V3>( lua, 1 ), In<V3>( lua, 2 ) ) ); } },
        LuaFunction{ "Project", []( lua_State *lua ) { return Out<V3>( lua, Project( In<V3>( lua, 1 ), In<V3>( lua, 2 ) ) ); } },
        LuaFunction{ "ProjectOnPlane", []( lua_State *lua ) { return Out<V3>( lua, In<V3>( lua, 1 ) - Project( In<V3>( lua, 1 ), In<V3>( lua, 2 ) ) ); } },
        LuaFunction{ "Angle", &VectorAngle },
        LuaFunction{ "ClampMagnitude", &ClampMagnitude },
        LuaFunction{ "MoveTowards", &MoveVectorTowards },
        LuaFunction{ "SmoothDamp", &SmoothDampVector },
    };

    // Arithmetic and == are the language's own, and exact.
    auto ExtendLuaVector3( lua_State *lua ) -> void {
        AddFunctions( lua, kVectorFunctions<V3> );
        AddFunctions( lua, kVector3Functions );
        AddConstant( lua, "Zero", V3{} );
        AddConstant( lua, "One", V3{ 1.0f, 1.0f, 1.0f } );
        AddConstant( lua, "Up", V3{ 0.0f, 1.0f, 0.0f } );
        AddConstant( lua, "Down", V3{ 0.0f, -1.0f, 0.0f } );
        AddConstant( lua, "Right", V3{ 1.0f, 0.0f, 0.0f } );
        AddConstant( lua, "Left", V3{ -1.0f, 0.0f, 0.0f } );
        AddConstant( lua, "Forward", V3{ 0.0f, 0.0f, 1.0f } );
        AddConstant( lua, "Back", V3{ 0.0f, 0.0f, -1.0f } );

        static constexpr eastl::array kMetamethods{
            LuaFunction{ "__tostring", []( lua_State *state ) {
                const auto value{ Check<V3>( state, 1 ) };
                return Push( state, fmt::format( "({:.3g}, {:.3g}, {:.3g})", value.mX, value.mY, value.mZ ) );
            } },
            LuaFunction{ "__newindex", []( lua_State *state ) -> int {
                luaL_error( state, "a Vector3 cannot be changed in place: assign a new one, as in v = Vector3( v.X, 2, v.Z )" );
            } },
        };
        AddLuaFunctions( lua, kMetamethods );
    }

    auto ExtendLuaVector4( lua_State *lua ) -> void {
        AddFunctions( lua, kVectorFunctions<V4> );
        AddLuaFunctions( lua, kVectorOperators<V4> );
        AddConstant( lua, "Zero", V4{} );
        AddConstant( lua, "One", V4{ 1.0f, 1.0f, 1.0f, 1.0f } );

        static constexpr LuaFunction kText{ "__tostring", []( lua_State *state ) {
            const auto value{ Check<V4>( state, 1 ) };
            return Push( state, fmt::format( "({:.3g}, {:.3g}, {:.3g}, {:.3g})", value.mX, value.mY, value.mZ, value.mW ) );
        } };
        AddLuaFunctions( lua, { &kText, 1 } );
    }

    // ---- Quaternion.

    static auto EulerToQuaternion( const core::float3 &degrees ) -> core::quat {
        return glm::normalize( glm::quat_cast( math::EntityRotationMatrix( degrees ) ) );
    }

    static auto LookRotation( const core::float3 &forward, const core::float3 &up ) -> core::quat {
        const auto z{ Unit( forward ) };
        const auto x{ Unit( glm::cross( up, z ) ) };

        if ( glm::length( z ) < kEpsilon || glm::length( x ) < kEpsilon ) {
            return { 1.0f, 0.0f, 0.0f, 0.0f };
        }

        return glm::normalize( glm::quat_cast( core::float3x3{ x, glm::cross( z, x ), z } ) );
    }

    // Degrees between two rotations.
    static auto GetAngle( const core::quat &a, const core::quat &b ) -> core::f32 {
        return glm::degrees( glm::acos( glm::min( glm::abs( glm::dot( a, b ) ), 1.0f ) ) * 2.0f );
    }

    static auto LerpQuaternion( lua_State *lua ) -> int {
        const auto first{ In<Q>( lua, 1 ) };
        auto second{ In<Q>( lua, 2 ) };
        second = glm::dot( first, second ) < 0.0f ? -second : second;
        return Out<Q>( lua, glm::normalize( glm::lerp( first, second, glm::clamp( Number( lua, 3 ), 0.0f, 1.0f ) ) ) );
    }

    static auto RotateTowards( lua_State *lua ) -> int {
        const auto from{ In<Q>( lua, 1 ) };
        const auto to{ In<Q>( lua, 2 ) };
        const auto angle{ GetAngle( from, to ) };
        return Out<Q>( lua, angle < kEpsilon ? to : glm::slerp( from, to, glm::min( 1.0f, Number( lua, 3 ) / angle ) ) );
    }

    static constexpr eastl::array kQuaternionFunctions{
        // Three angles, or one Vector3 of them.
        LuaFunction{ "Euler", []( lua_State *lua ) {
            const auto angles{ lua_isvector( lua, 1 ) ? In<V3>( lua, 1 ) : core::float3{ Number( lua, 1 ), Number( lua, 2 ), Number( lua, 3 ) } };
            return Out<Q>( lua, EulerToQuaternion( angles ) );
        } },
        LuaFunction{ "AngleAxis", []( lua_State *lua ) { return Out<Q>( lua, glm::angleAxis( glm::radians( Number( lua, 1 ) ), Unit( In<V3>( lua, 2 ) ) ) ); } },
        LuaFunction{ "LookRotation", []( lua_State *lua ) { return Out<Q>( lua, LookRotation( In<V3>( lua, 1 ), lua_isnoneornil( lua, 2 ) ? kUp : In<V3>( lua, 2 ) ) ); } },
        LuaFunction{ "FromToRotation", []( lua_State *lua ) { return Out<Q>( lua, glm::rotation( Unit( In<V3>( lua, 1 ) ), Unit( In<V3>( lua, 2 ) ) ) ); } },
        LuaFunction{ "Inverse", []( lua_State *lua ) { return Out<Q>( lua, glm::inverse( In<Q>( lua, 1 ) ) ); } },
        LuaFunction{ "Dot", []( lua_State *lua ) { return Push( lua, glm::dot( In<Q>( lua, 1 ), In<Q>( lua, 2 ) ) ); } },
        LuaFunction{ "Angle", []( lua_State *lua ) {
            const auto a{ In<Q>( lua, 1 ) };
            const auto b{ In<Q>( lua, 2 ) };
            return Push( lua, glm::abs( glm::dot( a, b ) ) > kQuaternionEqualDot ? 0.0f : GetAngle( a, b ) );
        } },
        LuaFunction{ "Slerp", []( lua_State *lua ) { return Out<Q>( lua, glm::slerp( In<Q>( lua, 1 ), In<Q>( lua, 2 ), glm::clamp( Number( lua, 3 ), 0.0f, 1.0f ) ) ); } },
        LuaFunction{ "Lerp", &LerpQuaternion },
        LuaFunction{ "RotateTowards", &RotateTowards },
    };

    static constexpr eastl::array kQuaternionOperators{
        // By another rotation, or a point to turn.
        LuaFunction{ "__mul", []( lua_State *lua ) {
            return lua_isvector( lua, 2 ) ? Out<V3>( lua, In<Q>( lua, 1 ) * In<V3>( lua, 2 ) ) : Out<Q>( lua, In<Q>( lua, 1 ) * In<Q>( lua, 2 ) );
        } },
        LuaFunction{ "__eq", []( lua_State *lua ) { return Push( lua, glm::dot( In<Q>( lua, 1 ), In<Q>( lua, 2 ) ) > kQuaternionEqualDot ); } },
        LuaFunction{ "__tostring", []( lua_State *lua ) {
            const auto value{ Check<Q>( lua, 1 ) };
            return Push( lua, fmt::format( "({:.4g}, {:.4g}, {:.4g}, {:.4g})", value.mX, value.mY, value.mZ, value.mW ) );
        } },
    };

    auto ExtendLuaQuaternion( lua_State *lua ) -> void {
        AddFunctions( lua, kQuaternionFunctions );
        AddLuaFunctions( lua, kQuaternionOperators );
        AddConstant( lua, "Identity", Q{ .mW = 1.0f } );
    }

    // ---- Color.

    static constexpr eastl::array kColorOperators{
        LuaFunction{ "__add", &Add<C> },
        // By another color or a number.
        LuaFunction{ "__mul", []( lua_State *lua ) {
            return lua_isnumber( lua, 2 ) ? Out<C>( lua, In<C>( lua, 1 ) * Number( lua, 2 ) ) : Out<C>( lua, In<C>( lua, 1 ) * In<C>( lua, 2 ) );
        } },
        LuaFunction{ "__tostring", []( lua_State *lua ) {
            const auto value{ Check<C>( lua, 1 ) };
            return Push( lua, fmt::format( "RGBA({:.3g}, {:.3g}, {:.3g}, {:.3g})", value.mR, value.mG, value.mB, value.mA ) );
        } },
    };

    auto ExtendLuaColor( lua_State *lua ) -> void {
        static constexpr LuaFunction kLerp{ "Lerp", &Lerp<C> };
        AddFunctions( lua, { &kLerp, 1 } );
        AddLuaFunctions( lua, kColorOperators );
        AddConstant( lua, "White", C{ 1.0f, 1.0f, 1.0f, 1.0f } );
        AddConstant( lua, "Black", C{ 0.0f, 0.0f, 0.0f, 1.0f } );
        AddConstant( lua, "Red", C{ 1.0f, 0.0f, 0.0f, 1.0f } );
        AddConstant( lua, "Green", C{ 0.0f, 1.0f, 0.0f, 1.0f } );
        AddConstant( lua, "Blue", C{ 0.0f, 0.0f, 1.0f, 1.0f } );
        AddConstant( lua, "Clear", C{} );
    }

    // ---- Mathf, as C#'s static class.

    static auto Repeat( core::f32 value, core::f32 length ) -> core::f32 {
        return glm::clamp( value - glm::floor( value / length ) * length, 0.0f, length );
    }

    static constexpr eastl::array kMathfFunctions{
        LuaFunction{ "Clamp", []( lua_State *lua ) { return Push( lua, glm::clamp( Number( lua, 1 ), Number( lua, 2 ), Number( lua, 3 ) ) ); } },
        LuaFunction{ "Clamp01", []( lua_State *lua ) { return Push( lua, glm::clamp( Number( lua, 1 ), 0.0f, 1.0f ) ); } },
        LuaFunction{ "Lerp", []( lua_State *lua ) { return Push( lua, glm::mix( Number( lua, 1 ), Number( lua, 2 ), glm::clamp( Number( lua, 3 ), 0.0f, 1.0f ) ) ); } },
        LuaFunction{ "LerpUnclamped", []( lua_State *lua ) { return Push( lua, glm::mix( Number( lua, 1 ), Number( lua, 2 ), Number( lua, 3 ) ) ); } },
        LuaFunction{ "InverseLerp", []( lua_State *lua ) {
            const auto a{ Number( lua, 1 ) };
            const auto b{ Number( lua, 2 ) };
            return Push( lua, a == b ? 0.0f : glm::clamp( ( Number( lua, 3 ) - a ) / ( b - a ), 0.0f, 1.0f ) );
        } },
        LuaFunction{ "SmoothStep", []( lua_State *lua ) { return Push( lua, glm::mix( Number( lua, 1 ), Number( lua, 2 ), glm::smoothstep( 0.0f, 1.0f, Number( lua, 3 ) ) ) ); } },
        LuaFunction{ "MoveTowards", []( lua_State *lua ) {
            const auto current{ Number( lua, 1 ) };
            const auto target{ Number( lua, 2 ) };
            const auto step{ Number( lua, 3 ) };
            return Push( lua, glm::abs( target - current ) <= step ? target : current + glm::sign( target - current ) * step );
        } },
        LuaFunction{ "SmoothDamp", []( lua_State *lua ) {
            auto velocity{ Number( lua, 3 ) };
            const auto result{ SmoothDamp( Number( lua, 1 ), Number( lua, 2 ), velocity, Number( lua, 4 ), Number( lua, 5 ) ) };
            return Push( lua, result ) + Push( lua, velocity );
        } },
        LuaFunction{ "Repeat", []( lua_State *lua ) { return Push( lua, Repeat( Number( lua, 1 ), Number( lua, 2 ) ) ); } },
        LuaFunction{ "PingPong", []( lua_State *lua ) {
            const auto length{ Number( lua, 2 ) };
            return Push( lua, length - glm::abs( Repeat( Number( lua, 1 ), length * 2.0f ) - length ) );
        } },
        LuaFunction{ "DeltaAngle", []( lua_State *lua ) {
            const auto delta{ Repeat( Number( lua, 2 ) - Number( lua, 1 ), 360.0f ) };
            return Push( lua, delta > 180.0f ? delta - 360.0f : delta );
        } },
        LuaFunction{ "Sign", []( lua_State *lua ) { return Push( lua, Number( lua, 1 ) >= 0.0f ? 1.0f : -1.0f ); } },
    };

    auto ExtendLuaScriptApi( lua_State *lua ) -> void {
        lua_newtable( lua );
        AddLuaFunctions( lua, kMathfFunctions );

        const auto addNumber{ [lua]( const char *name, core::f32 value ) {
            Push( lua, value );
            lua_setfield( lua, -2, name );
        } };

        addNumber( "PI", glm::pi<core::f32>() );
        addNumber( "Deg2Rad", glm::pi<core::f32>() / 180.0f );
        addNumber( "Rad2Deg", 180.0f / glm::pi<core::f32>() );
        addNumber( "Epsilon", kEpsilon );
        lua_setglobal( lua, "Mathf" );
    }

}// namespace mikoto::scripting::api
