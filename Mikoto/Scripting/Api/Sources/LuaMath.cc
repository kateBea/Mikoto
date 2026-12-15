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

#include <tuple>

#include <fmt/format.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/vector_angle.hpp>

#include <Math/Math.hh>

#include <Scripting/Api/LuaScriptApi.hh>
#include <Scripting/Api/ScriptApiBridge.hh>

namespace mikoto::scripting::api {

    // As C#'s Mathf: lengths below this are zero; squared distances below this compare equal.
    static constexpr core::f32 kEpsilon{ 1.0e-6f };
    static constexpr core::f32 kComparisonEpsilon{ 1.0e-10f };
    static constexpr core::f32 kQuaternionEqualDot{ 0.999999f };

    // SmoothDamp's approximation of exp( -x ) ( Game Programming Gems 4, 1.10 ), as C#.
    static constexpr core::f32 kDampLinear{ 0.48f };
    static constexpr core::f32 kDampSquare{ 0.235f };

    static constexpr core::float3 kUp{ 0.0f, 1.0f, 0.0f };

    template<typename Abi, typename Engine>
    static auto Out( const Engine &value ) -> Abi {
        Abi result{};
        ToAbi( value, result );
        return result;
    }

    static auto Normalize( const core::float3 &value ) -> core::float3 {
        return glm::length( value ) > kEpsilon ? glm::normalize( value ) : core::float3{ 0.0f };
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

    // Shared by the vector types: the operators every vector has.
    template<typename Abi>
    static auto AddVectorOperators( sol::usertype<Abi> &type ) -> void {
        type[sol::meta_function::addition] = []( const Abi &a, const Abi &b ) { return Out<Abi>( FromAbi( a ) + FromAbi( b ) ); };
        type[sol::meta_function::subtraction] = []( const Abi &a, const Abi &b ) { return Out<Abi>( FromAbi( a ) - FromAbi( b ) ); };
        type[sol::meta_function::unary_minus] = []( const Abi &a ) { return Out<Abi>( -FromAbi( a ) ); };
        type[sol::meta_function::division] = []( const Abi &a, core::f32 b ) { return Out<Abi>( FromAbi( a ) / b ); };
        type[sol::meta_function::multiplication] = sol::overload(
            []( const Abi &a, core::f32 b ) { return Out<Abi>( FromAbi( a ) * b ); },
            []( core::f32 a, const Abi &b ) { return Out<Abi>( a * FromAbi( b ) ); } );
        type[sol::meta_function::equal_to] = []( const Abi &a, const Abi &b ) {
            const auto difference{ FromAbi( a ) - FromAbi( b ) };
            return glm::dot( difference, difference ) < kComparisonEpsilon;
        };
        type["Magnitude"] = sol::readonly_property( []( const Abi &a ) { return glm::length( FromAbi( a ) ); } );
        type["SqrMagnitude"] = sol::readonly_property( []( const Abi &a ) { return glm::dot( FromAbi( a ), FromAbi( a ) ); } );
        type["Normalized"] = sol::readonly_property( []( const Abi &a ) {
            const auto value{ FromAbi( a ) };
            return Out<Abi>( glm::length( value ) > kEpsilon ? glm::normalize( value ) : decltype( value ){ 0.0f } );
        } );
        type["Dot"] = []( const Abi &a, const Abi &b ) { return glm::dot( FromAbi( a ), FromAbi( b ) ); };
        type["Distance"] = []( const Abi &a, const Abi &b ) { return glm::distance( FromAbi( a ), FromAbi( b ) ); };
        type["Lerp"] = []( const Abi &a, const Abi &b, core::f32 t ) { return Out<Abi>( glm::mix( FromAbi( a ), FromAbi( b ), glm::clamp( t, 0.0f, 1.0f ) ) ); };
        type["LerpUnclamped"] = []( const Abi &a, const Abi &b, core::f32 t ) { return Out<Abi>( glm::mix( FromAbi( a ), FromAbi( b ), t ) ); };
        type["Scale"] = []( const Abi &a, const Abi &b ) { return Out<Abi>( FromAbi( a ) * FromAbi( b ) ); };
    }

    auto ExtendLuaValueType( sol::state &, sol::usertype<abi::Vector2> &type ) -> void {
        AddVectorOperators( type );
        type["Zero"] = sol::var( abi::Vector2{} );
        type["One"] = sol::var( abi::Vector2{ 1.0f, 1.0f } );
        type["Up"] = sol::var( abi::Vector2{ 0.0f, 1.0f } );
        type["Right"] = sol::var( abi::Vector2{ 1.0f, 0.0f } );
        type[sol::meta_function::to_string] = []( const abi::Vector2 &a ) { return fmt::format( "({:.3g}, {:.3g})", a.mX, a.mY ); };
    }

    auto ExtendLuaValueType( sol::state &, sol::usertype<abi::Vector3> &type ) -> void {
        AddVectorOperators( type );
        type["Zero"] = sol::var( abi::Vector3{} );
        type["One"] = sol::var( abi::Vector3{ 1.0f, 1.0f, 1.0f } );
        type["Up"] = sol::var( abi::Vector3{ 0.0f, 1.0f, 0.0f } );
        type["Down"] = sol::var( abi::Vector3{ 0.0f, -1.0f, 0.0f } );
        type["Right"] = sol::var( abi::Vector3{ 1.0f, 0.0f, 0.0f } );
        type["Left"] = sol::var( abi::Vector3{ -1.0f, 0.0f, 0.0f } );
        type["Forward"] = sol::var( abi::Vector3{ 0.0f, 0.0f, 1.0f } );
        type["Back"] = sol::var( abi::Vector3{ 0.0f, 0.0f, -1.0f } );

        using V = abi::Vector3;
        type["Cross"] = []( const V &a, const V &b ) { return Out<V>( glm::cross( FromAbi( a ), FromAbi( b ) ) ); };
        type["Reflect"] = []( const V &direction, const V &normal ) { return Out<V>( glm::reflect( FromAbi( direction ), FromAbi( normal ) ) ); };
        type["Project"] = []( const V &vector, const V &normal ) {
            const auto n{ FromAbi( normal ) };
            return Out<V>( n * ( glm::dot( FromAbi( vector ), n ) / glm::max( glm::dot( n, n ), kEpsilon ) ) );
        };
        type["ProjectOnPlane"] = []( const V &vector, const V &normal ) {
            const auto n{ FromAbi( normal ) };
            const auto v{ FromAbi( vector ) };
            return Out<V>( v - n * ( glm::dot( v, n ) / glm::max( glm::dot( n, n ), kEpsilon ) ) );
        };
        type["Angle"] = []( const V &from, const V &to ) {
            const auto a{ Normalize( FromAbi( from ) ) };
            const auto b{ Normalize( FromAbi( to ) ) };
            return glm::degrees( glm::acos( glm::clamp( glm::dot( a, b ), -1.0f, 1.0f ) ) );
        };
        type["ClampMagnitude"] = []( const V &vector, core::f32 maxLength ) {
            const auto v{ FromAbi( vector ) };
            return Out<V>( glm::length( v ) > maxLength ? Normalize( v ) * maxLength : v );
        };
        type["MoveTowards"] = []( const V &current, const V &target, core::f32 maxDistanceDelta ) {
            const auto toTarget{ FromAbi( target ) - FromAbi( current ) };
            const auto distance{ glm::length( toTarget ) };
            return Out<V>( distance <= maxDistanceDelta || distance < kEpsilon ? FromAbi( target ) : FromAbi( current ) + toTarget / distance * maxDistanceDelta );
        };

        // Lua has no ref parameters: SmoothDamp returns the value and the new velocity.
        type["SmoothDamp"] = []( const V &current, const V &target, const V &velocity, core::f32 smoothTime, core::f32 deltaTime ) {
            auto speed{ FromAbi( velocity ) };
            const auto value{ FromAbi( current ) };
            const auto goal{ FromAbi( target ) };
            const core::float3 result{ SmoothDamp( value.x, goal.x, speed.x, smoothTime, deltaTime ), SmoothDamp( value.y, goal.y, speed.y, smoothTime, deltaTime ),
                SmoothDamp( value.z, goal.z, speed.z, smoothTime, deltaTime ) };
            return std::make_tuple( Out<V>( result ), Out<V>( speed ) );
        };
        type[sol::meta_function::to_string] = []( const V &a ) { return fmt::format( "({:.3g}, {:.3g}, {:.3g})", a.mX, a.mY, a.mZ ); };
    }

    auto ExtendLuaValueType( sol::state &, sol::usertype<abi::Vector4> &type ) -> void {
        AddVectorOperators( type );
        type["Zero"] = sol::var( abi::Vector4{} );
        type["One"] = sol::var( abi::Vector4{ 1.0f, 1.0f, 1.0f, 1.0f } );
        type[sol::meta_function::to_string] = []( const abi::Vector4 &a ) { return fmt::format( "({:.3g}, {:.3g}, {:.3g}, {:.3g})", a.mX, a.mY, a.mZ, a.mW ); };
    }

    static auto EulerToQuaternion( const core::float3 &degrees ) -> core::quat {
        return glm::normalize( glm::quat_cast( math::EntityRotationMatrix( degrees ) ) );
    }

    static auto LookRotation( const core::float3 &forward, const core::float3 &up ) -> core::quat {
        const auto z{ Normalize( forward ) };
        const auto x{ Normalize( glm::cross( up, z ) ) };

        if ( glm::length( z ) < kEpsilon || glm::length( x ) < kEpsilon ) {
            return { 1.0f, 0.0f, 0.0f, 0.0f };
        }

        return glm::normalize( glm::quat_cast( core::float3x3{ x, glm::cross( z, x ), z } ) );
    }

    auto ExtendLuaValueType( sol::state &, sol::usertype<abi::Quaternion> &type ) -> void {
        using Q = abi::Quaternion;
        using V = abi::Vector3;

        type["Identity"] = sol::var( Q{ .mW = 1.0f } );
        type["Euler"] = sol::overload( []( core::f32 x, core::f32 y, core::f32 z ) { return Out<Q>( EulerToQuaternion( { x, y, z } ) ); },
            []( const V &angles ) { return Out<Q>( EulerToQuaternion( FromAbi( angles ) ) ); } );
        type["AngleAxis"] = []( core::f32 angle, const V &axis ) { return Out<Q>( glm::angleAxis( glm::radians( angle ), Normalize( FromAbi( axis ) ) ) ); };
        type["LookRotation"] = sol::overload( []( const V &forward ) { return Out<Q>( LookRotation( FromAbi( forward ), kUp ) ); },
            []( const V &forward, const V &up ) { return Out<Q>( LookRotation( FromAbi( forward ), FromAbi( up ) ) ); } );
        type["FromToRotation"] = []( const V &from, const V &to ) { return Out<Q>( glm::rotation( Normalize( FromAbi( from ) ), Normalize( FromAbi( to ) ) ) ); };
        type["Inverse"] = []( const Q &value ) { return Out<Q>( glm::inverse( FromAbi( value ) ) ); };
        type["Dot"] = []( const Q &a, const Q &b ) { return glm::dot( FromAbi( a ), FromAbi( b ) ); };
        type["Angle"] = []( const Q &a, const Q &b ) {
            const auto dot{ glm::min( glm::abs( glm::dot( FromAbi( a ), FromAbi( b ) ) ), 1.0f ) };
            return dot > kQuaternionEqualDot ? 0.0f : glm::degrees( glm::acos( dot ) * 2.0f );
        };
        type["Slerp"] = []( const Q &a, const Q &b, core::f32 t ) { return Out<Q>( glm::slerp( FromAbi( a ), FromAbi( b ), glm::clamp( t, 0.0f, 1.0f ) ) ); };
        type["Lerp"] = []( const Q &a, const Q &b, core::f32 t ) {
            const auto first{ FromAbi( a ) };
            auto second{ FromAbi( b ) };
            second = glm::dot( first, second ) < 0.0f ? -second : second;
            return Out<Q>( glm::normalize( glm::lerp( first, second, glm::clamp( t, 0.0f, 1.0f ) ) ) );
        };
        type["RotateTowards"] = []( const Q &from, const Q &to, core::f32 maxDegreesDelta ) {
            const auto a{ FromAbi( from ) };
            const auto b{ FromAbi( to ) };
            const auto dot{ glm::min( glm::abs( glm::dot( a, b ) ), 1.0f ) };
            const auto angle{ glm::degrees( glm::acos( dot ) * 2.0f ) };
            return Out<Q>( angle < kEpsilon ? b : glm::slerp( a, b, glm::min( 1.0f, maxDegreesDelta / angle ) ) );
        };
        type["EulerAngles"] = sol::readonly_property( []( const Q &value ) { return Out<V>( math::EntityRotationDegrees( glm::mat4_cast( FromAbi( value ) ) ) ); } );
        type["Normalized"] = sol::readonly_property( []( const Q &value ) { return Out<Q>( glm::normalize( FromAbi( value ) ) ); } );
        type[sol::meta_function::multiplication] = sol::overload( []( const Q &a, const Q &b ) { return Out<Q>( FromAbi( a ) * FromAbi( b ) ); },
            []( const Q &rotation, const V &point ) { return Out<V>( FromAbi( rotation ) * FromAbi( point ) ); } );
        type[sol::meta_function::equal_to] = []( const Q &a, const Q &b ) { return glm::dot( FromAbi( a ), FromAbi( b ) ) > kQuaternionEqualDot; };
        type[sol::meta_function::to_string] = []( const Q &a ) { return fmt::format( "({:.4g}, {:.4g}, {:.4g}, {:.4g})", a.mX, a.mY, a.mZ, a.mW ); };
    }

    auto ExtendLuaValueType( sol::state &, sol::usertype<abi::Color> &type ) -> void {
        using C = abi::Color;

        type["White"] = sol::var( C{ 1.0f, 1.0f, 1.0f, 1.0f } );
        type["Black"] = sol::var( C{ 0.0f, 0.0f, 0.0f, 1.0f } );
        type["Red"] = sol::var( C{ 1.0f, 0.0f, 0.0f, 1.0f } );
        type["Green"] = sol::var( C{ 0.0f, 1.0f, 0.0f, 1.0f } );
        type["Blue"] = sol::var( C{ 0.0f, 0.0f, 1.0f, 1.0f } );
        type["Clear"] = sol::var( C{} );
        type["Lerp"] = []( const C &a, const C &b, core::f32 t ) { return Out<C>( glm::mix( FromAbi( a ), FromAbi( b ), glm::clamp( t, 0.0f, 1.0f ) ) ); };
        type[sol::meta_function::addition] = []( const C &a, const C &b ) { return Out<C>( FromAbi( a ) + FromAbi( b ) ); };
        type[sol::meta_function::multiplication] = sol::overload( []( const C &a, const C &b ) { return Out<C>( FromAbi( a ) * FromAbi( b ) ); },
            []( const C &a, core::f32 b ) { return Out<C>( FromAbi( a ) * b ); } );
        type[sol::meta_function::to_string] = []( const C &a ) { return fmt::format( "RGBA({:.3g}, {:.3g}, {:.3g}, {:.3g})", a.mR, a.mG, a.mB, a.mA ); };
    }

    // Mathf as a table of functions and constants, as C#'s static class.
    auto ExtendLuaScriptApi( sol::state &lua ) -> void {
        auto mathf{ lua.create_named_table( "Mathf" ) };
        mathf["PI"] = glm::pi<core::f32>();
        mathf["Deg2Rad"] = glm::pi<core::f32>() / 180.0f;
        mathf["Rad2Deg"] = 180.0f / glm::pi<core::f32>();
        mathf["Epsilon"] = kEpsilon;
        mathf["Clamp"] = []( core::f32 value, core::f32 min, core::f32 max ) { return glm::clamp( value, min, max ); };
        mathf["Clamp01"] = []( core::f32 value ) { return glm::clamp( value, 0.0f, 1.0f ); };
        mathf["Lerp"] = []( core::f32 a, core::f32 b, core::f32 t ) { return glm::mix( a, b, glm::clamp( t, 0.0f, 1.0f ) ); };
        mathf["LerpUnclamped"] = []( core::f32 a, core::f32 b, core::f32 t ) { return glm::mix( a, b, t ); };
        mathf["InverseLerp"] = []( core::f32 a, core::f32 b, core::f32 value ) { return a == b ? 0.0f : glm::clamp( ( value - a ) / ( b - a ), 0.0f, 1.0f ); };
        mathf["SmoothStep"] = []( core::f32 from, core::f32 to, core::f32 t ) { return glm::mix( from, to, glm::smoothstep( 0.0f, 1.0f, t ) ); };
        mathf["MoveTowards"] = []( core::f32 current, core::f32 target, core::f32 maxDelta ) {
            return glm::abs( target - current ) <= maxDelta ? target : current + glm::sign( target - current ) * maxDelta;
        };
        mathf["SmoothDamp"] = []( core::f32 current, core::f32 target, core::f32 velocity, core::f32 smoothTime, core::f32 deltaTime ) {
            const auto result{ SmoothDamp( current, target, velocity, smoothTime, deltaTime ) };
            return std::make_tuple( result, velocity );
        };
        mathf["Repeat"] = []( core::f32 value, core::f32 length ) { return glm::clamp( value - glm::floor( value / length ) * length, 0.0f, length ); };
        mathf["PingPong"] = []( core::f32 value, core::f32 length ) {
            const auto repeated{ glm::clamp( value - glm::floor( value / ( length * 2.0f ) ) * length * 2.0f, 0.0f, length * 2.0f ) };
            return length - glm::abs( repeated - length );
        };
        mathf["DeltaAngle"] = []( core::f32 current, core::f32 target ) {
            const auto delta{ glm::mod( glm::mod( target - current, 360.0f ) + 360.0f, 360.0f ) };
            return delta > 180.0f ? delta - 360.0f : delta;
        };
        mathf["Sign"] = []( core::f32 value ) { return value >= 0.0f ? 1.0f : -1.0f; };
    }

}// namespace mikoto::scripting::api
