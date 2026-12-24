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


#ifndef MIKOTO_MATH_HH
#define MIKOTO_MATH_HH

// Vector and rotation math for native scripts, the same functions C# has on Vector3,
// Quaternion and Mathf ( Mathf.cs, Vectors.cs, Quaternion.cs ) and Lua on its math types.
// Operators live with the ABI structs so argument-dependent lookup finds them.

#include <algorithm>
#include <cmath>
#include <numbers>

#include "MikotoScriptApi.g.hh"

namespace mikoto::scripting::abi {

    inline constexpr auto operator+( const Vector2 &a, const Vector2 &b ) -> Vector2 { return { a.mX + b.mX, a.mY + b.mY }; }
    inline constexpr auto operator-( const Vector2 &a, const Vector2 &b ) -> Vector2 { return { a.mX - b.mX, a.mY - b.mY }; }
    inline constexpr auto operator-( const Vector2 &value ) -> Vector2 { return { -value.mX, -value.mY }; }
    inline constexpr auto operator*( const Vector2 &a, float b ) -> Vector2 { return { a.mX * b, a.mY * b }; }
    inline constexpr auto operator*( float a, const Vector2 &b ) -> Vector2 { return b * a; }
    inline constexpr auto operator/( const Vector2 &a, float b ) -> Vector2 { return { a.mX / b, a.mY / b }; }

    inline constexpr auto operator+( const Vector3 &a, const Vector3 &b ) -> Vector3 { return { a.mX + b.mX, a.mY + b.mY, a.mZ + b.mZ }; }
    inline constexpr auto operator-( const Vector3 &a, const Vector3 &b ) -> Vector3 { return { a.mX - b.mX, a.mY - b.mY, a.mZ - b.mZ }; }
    inline constexpr auto operator-( const Vector3 &value ) -> Vector3 { return { -value.mX, -value.mY, -value.mZ }; }
    inline constexpr auto operator*( const Vector3 &a, float b ) -> Vector3 { return { a.mX * b, a.mY * b, a.mZ * b }; }
    inline constexpr auto operator*( float a, const Vector3 &b ) -> Vector3 { return b * a; }
    inline constexpr auto operator/( const Vector3 &a, float b ) -> Vector3 { return { a.mX / b, a.mY / b, a.mZ / b }; }

    inline constexpr auto operator+=( Vector3 &a, const Vector3 &b ) -> Vector3 & { return a = a + b; }
    inline constexpr auto operator-=( Vector3 &a, const Vector3 &b ) -> Vector3 & { return a = a - b; }
    inline constexpr auto operator*=( Vector3 &a, float b ) -> Vector3 & { return a = a * b; }

    inline constexpr auto operator*( const Quaternion &a, const Quaternion &b ) -> Quaternion {
        return {
            a.mW * b.mX + a.mX * b.mW + a.mY * b.mZ - a.mZ * b.mY,
            a.mW * b.mY - a.mX * b.mZ + a.mY * b.mW + a.mZ * b.mX,
            a.mW * b.mZ + a.mX * b.mY - a.mY * b.mX + a.mZ * b.mW,
            a.mW * b.mW - a.mX * b.mX - a.mY * b.mY - a.mZ * b.mZ,
        };
    }

    /**
     * v' = v + 2w ( q x v ) + 2 q x ( q x v ), q the vector part.
     * https://fgiesen.wordpress.com/2019/02/09/rotating-a-single-vector-using-a-quaternion/
     */
    inline constexpr auto operator*( const Quaternion &rotation, const Vector3 &point ) -> Vector3 {
        const Vector3 q{ rotation.mX, rotation.mY, rotation.mZ };
        const auto cross{ []( const Vector3 &a, const Vector3 &b ) -> Vector3 {
            return { a.mY * b.mZ - a.mZ * b.mY, a.mZ * b.mX - a.mX * b.mZ, a.mX * b.mY - a.mY * b.mX };
        } };
        const auto t{ cross( q, point ) * 2.0f };
        return point + t * rotation.mW + cross( q, t );
    }

    /** Scaling a color keeps alpha: a brighter emission, the same opacity. */
    inline constexpr auto operator*( const Color &a, float b ) -> Color { return { a.mR * b, a.mG * b, a.mB * b, a.mA }; }
    inline constexpr auto operator*( float a, const Color &b ) -> Color { return b * a; }

}// namespace mikoto::scripting::abi

namespace mikoto::script {

    namespace Mathf {
        inline constexpr float PI{ std::numbers::pi_v<float> };
        inline constexpr float Deg2Rad{ PI / 180.0f };
        inline constexpr float Rad2Deg{ 180.0f / PI };

        /** Lengths below this count as zero ( normalizing, look directions ). */
        inline constexpr float Epsilon{ 1e-6f };

        /** SmoothDamp's polynomial approximation of exp( -x ) ( Game Programming Gems 4, 1.10 ). */
        inline constexpr float kDampLinear{ 0.48f };
        inline constexpr float kDampSquare{ 0.235f };

        inline constexpr auto Clamp( float value, float min, float max ) -> float { return value < min ? min : value > max ? max : value; }
        inline constexpr auto Clamp01( float value ) -> float { return Clamp( value, 0.0f, 1.0f ); }
        inline constexpr auto Lerp( float a, float b, float t ) -> float { return a + ( b - a ) * Clamp01( t ); }
        inline constexpr auto InverseLerp( float a, float b, float value ) -> float { return a == b ? 0.0f : Clamp01( ( value - a ) / ( b - a ) ); }

        inline auto MoveTowards( float current, float target, float maxDelta ) -> float {
            return std::abs( target - current ) <= maxDelta ? target : current + ( target > current ? maxDelta : -maxDelta );
        }

        inline auto Repeat( float value, float length ) -> float { return Clamp( value - std::floor( value / length ) * length, 0.0f, length ); }

        /** The shortest signed difference between two angles in degrees. */
        inline auto DeltaAngle( float current, float target ) -> float {
            constexpr float kFullTurn{ 360.0f };
            constexpr float kHalfTurn{ 180.0f };
            const auto delta{ Repeat( target - current, kFullTurn ) };
            return delta > kHalfTurn ? delta - kFullTurn : delta;
        }

        inline auto LerpAngle( float a, float b, float t ) -> float { return a + DeltaAngle( a, b ) * Clamp01( t ); }

        /** Unity's SmoothDamp: a critically damped spring toward target ( Game Programming Gems 4, 1.10 ). */
        inline auto SmoothDamp( float current, float target, float &velocity, float smoothTime, float deltaTime ) -> float {
            smoothTime = std::max( Epsilon, smoothTime );
            const auto omega{ 2.0f / smoothTime };
            const auto x{ omega * deltaTime };
            const auto decay{ 1.0f / ( 1.0f + x + kDampLinear * x * x + kDampSquare * x * x * x ) };
            const auto change{ current - target };
            const auto temp{ ( velocity + omega * change ) * deltaTime };
            velocity = ( velocity - omega * temp ) * decay;
            auto result{ target + ( change + temp ) * decay };

            // Never overshoot the target.
            if ( ( target - current > 0.0f ) == ( result > target ) ) {
                result = target;
                velocity = 0.0f;
            }

            return result;
        }
    }// namespace Mathf

    inline constexpr Vector3 kUp{ 0.0f, 1.0f, 0.0f };
    inline constexpr Vector3 kRight{ 1.0f, 0.0f, 0.0f };
    inline constexpr Vector3 kForward{ 0.0f, 0.0f, 1.0f };

    inline constexpr auto Dot( const Vector3 &a, const Vector3 &b ) -> float { return a.mX * b.mX + a.mY * b.mY + a.mZ * b.mZ; }
    inline constexpr auto Cross( const Vector3 &a, const Vector3 &b ) -> Vector3 {
        return { a.mY * b.mZ - a.mZ * b.mY, a.mZ * b.mX - a.mX * b.mZ, a.mX * b.mY - a.mY * b.mX };
    }

    inline auto Magnitude( const Vector3 &value ) -> float { return std::sqrt( Dot( value, value ) ); }
    inline auto Distance( const Vector3 &a, const Vector3 &b ) -> float { return Magnitude( a - b ); }

    /** The unit vector along value, or zero for a vector too short to have a direction. */
    inline auto Normalize( const Vector3 &value ) -> Vector3 {
        const auto length{ Magnitude( value ) };
        return length < Mathf::Epsilon ? Vector3{} : value / length;
    }

    inline constexpr auto Lerp( const Vector3 &a, const Vector3 &b, float t ) -> Vector3 { return a + ( b - a ) * Mathf::Clamp01( t ); }
    inline constexpr auto Scale( const Vector3 &a, const Vector3 &b ) -> Vector3 { return { a.mX * b.mX, a.mY * b.mY, a.mZ * b.mZ }; }
    inline auto ProjectOnPlane( const Vector3 &vector, const Vector3 &normal ) -> Vector3 {
        return vector - normal * ( Dot( vector, normal ) / std::max( Dot( normal, normal ), Mathf::Epsilon ) );
    }

    /** Moves current toward target by at most maxDistanceDelta, without overshooting. */
    inline auto MoveTowards( const Vector3 &current, const Vector3 &target, float maxDistanceDelta ) -> Vector3 {
        const auto toTarget{ target - current };
        const auto distance{ Magnitude( toTarget ) };
        return distance <= maxDistanceDelta || distance < Mathf::Epsilon ? target : current + toTarget / distance * maxDistanceDelta;
    }

    inline auto SmoothDamp( const Vector3 &current, const Vector3 &target, Vector3 &velocity, float smoothTime, float deltaTime ) -> Vector3 {
        return {
            Mathf::SmoothDamp( current.mX, target.mX, velocity.mX, smoothTime, deltaTime ),
            Mathf::SmoothDamp( current.mY, target.mY, velocity.mY, smoothTime, deltaTime ),
            Mathf::SmoothDamp( current.mZ, target.mZ, velocity.mZ, smoothTime, deltaTime ),
        };
    }

    /** Colors blend per channel. */
    inline constexpr auto Lerp( const Color &a, const Color &b, float t ) -> Color {
        const auto k{ Mathf::Clamp01( t ) };
        return { a.mR + ( b.mR - a.mR ) * k, a.mG + ( b.mG - a.mG ) * k, a.mB + ( b.mB - a.mB ) * k, a.mA + ( b.mA - a.mA ) * k };
    }

    inline constexpr Color kBlack{ 0.0f, 0.0f, 0.0f, 1.0f };
    inline constexpr Color kWhite{ 1.0f, 1.0f, 1.0f, 1.0f };

    inline constexpr Quaternion kIdentity{ 0.0f, 0.0f, 0.0f, 1.0f };

    /** A rotation of angle degrees about axis. */
    inline auto AngleAxis( float angle, const Vector3 &axis ) -> Quaternion {
        const auto unit{ Normalize( axis ) };
        const auto half{ angle * Mathf::Deg2Rad * 0.5f };
        const auto sine{ std::sin( half ) };
        return { unit.mX * sine, unit.mY * sine, unit.mZ * sine, std::cos( half ) };
    }

    /** A rotation from Euler angles in degrees, applied Z, then X, then Y ( Unity's order ). */
    inline auto Euler( const Vector3 &angles ) -> Quaternion {
        return AngleAxis( angles.mY, kUp ) * AngleAxis( angles.mX, kRight ) * AngleAxis( angles.mZ, kForward );
    }

    inline constexpr auto Inverse( const Quaternion &value ) -> Quaternion { return { -value.mX, -value.mY, -value.mZ, value.mW }; }

    /** The rotation whose forward ( +Z ) is forward and whose up is as close to up as it can be. */
    inline auto LookRotation( const Vector3 &forward, const Vector3 &up = kUp ) -> Quaternion {
        const auto z{ Normalize( forward ) };
        const auto x{ Normalize( Cross( up, z ) ) };

        if ( Dot( z, z ) < Mathf::Epsilon || Dot( x, x ) < Mathf::Epsilon ) {
            return kIdentity;
        }

        const auto y{ Cross( z, x ) };

        // Shepperd's method: the largest of the four candidates keeps the division stable.
        // https://doi.org/10.2514/3.55767b
        const auto trace{ x.mX + y.mY + z.mZ };

        if ( trace > 0.0f ) {
            const auto s{ std::sqrt( trace + 1.0f ) * 2.0f };
            return { ( y.mZ - z.mY ) / s, ( z.mX - x.mZ ) / s, ( x.mY - y.mX ) / s, 0.25f * s };
        }

        if ( x.mX > y.mY && x.mX > z.mZ ) {
            const auto s{ std::sqrt( 1.0f + x.mX - y.mY - z.mZ ) * 2.0f };
            return { 0.25f * s, ( y.mX + x.mY ) / s, ( z.mX + x.mZ ) / s, ( y.mZ - z.mY ) / s };
        }

        if ( y.mY > z.mZ ) {
            const auto s{ std::sqrt( 1.0f + y.mY - x.mX - z.mZ ) * 2.0f };
            return { ( y.mX + x.mY ) / s, 0.25f * s, ( z.mY + y.mZ ) / s, ( z.mX - x.mZ ) / s };
        }

        const auto s{ std::sqrt( 1.0f + z.mZ - x.mX - y.mY ) * 2.0f };
        return { ( z.mX + x.mZ ) / s, ( z.mY + y.mZ ) / s, 0.25f * s, ( x.mY - y.mX ) / s };
    }

    /** Spherical interpolation, clamped t, along the shorter arc. */
    inline auto Slerp( const Quaternion &a, Quaternion b, float t ) -> Quaternion {
        constexpr float kLinearDot{ 0.999999f };
        t = Mathf::Clamp01( t );
        auto dot{ a.mX * b.mX + a.mY * b.mY + a.mZ * b.mZ + a.mW * b.mW };

        if ( dot < 0.0f ) {
            b = { -b.mX, -b.mY, -b.mZ, -b.mW };
            dot = -dot;
        }

        // Nearly equal rotations: the arc is a line ( renormalized ).
        auto wa{ 1.0f - t };
        auto wb{ t };

        if ( dot < kLinearDot ) {
            const auto angle{ std::acos( dot ) };
            const auto sine{ std::sin( angle ) };
            wa = std::sin( ( 1.0f - t ) * angle ) / sine;
            wb = std::sin( t * angle ) / sine;
        }

        const Quaternion result{ wa * a.mX + wb * b.mX, wa * a.mY + wb * b.mY, wa * a.mZ + wb * b.mZ, wa * a.mW + wb * b.mW };
        const auto length{ std::sqrt( result.mX * result.mX + result.mY * result.mY + result.mZ * result.mZ + result.mW * result.mW ) };
        return { result.mX / length, result.mY / length, result.mZ / length, result.mW / length };
    }

}// namespace mikoto::script

#endif// MIKOTO_MATH_HH
