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

// Triangle sampling for area lights ( PBRT v4 6.5.4 ). Far or tiny triangles are sampled uniformly
// by area; triangles that cover a useful solid angle from the receiving point are sampled
// uniformly in that solid angle ( Arvo's spherical triangle sampling ), which removes the
// 1 / d^2 and cos theta_l variance of area sampling for large nearby emitters.

#pragma once

#include "Scattering.slang"

// Spherical sampling is used between these solid angles ( Triangle::MinSphericalSampleArea and
// MaxSphericalSampleArea ): below, it is numerically unreliable; above, the triangle is so close
// that area sampling's cosine term matters less than the spherical warp's distortion.
static const float kMinSphericalSampleArea = 3e-4;
static const float kMaxSphericalSampleArea = 6.22;

/** Solid angle of the spherical triangle with unit corners a, b, c ( 3.8.2, Van Oosterom and
 *  Strackee ): Omega = | 2 atan2( a . ( b x c ), 1 + a . b + a . c + b . c ) |. */
float SphericalTriangleArea( float3 a, float3 b, float3 c ) {
    return abs( 2.0 * atan2( dot( a, cross( b, c ) ), 1.0 + dot( a, b ) + dot( a, c ) + dot( b, c ) ) );
}

float TriangleSolidAngle( float3 p0, float3 p1, float3 p2, float3 p ) {
    return SphericalTriangleArea( normalize( p0 - p ), normalize( p1 - p ), normalize( p2 - p ) );
}

bool UseSphericalTriangleSampling( float solidAngle ) {
    return solidAngle >= kMinSphericalSampleArea && solidAngle <= kMaxSphericalSampleArea;
}

/** Uniform barycentrics over a triangle ( 6.5.4, SampleUniformTriangle ): folds the unit square
 *  onto the triangle without a square root, returning ( b0, b1, b2 ). */
float3 SampleUniformTriangle( float2 u ) {
    float b0;
    float b1;

    if ( u.x < u.y ) {
        b0 = u.x * 0.5;
        b1 = u.y - b0;
    }
    else {
        b1 = u.y * 0.5;
        b0 = u.x - b1;
    }

    return float3( b0, b1, 1.0 - b0 - b1 );
}

float SafeSqrtOneMinusSquare( float x ) {
    return sqrt( max( 0.0, 1.0 - x * x ) );
}

float3 GramSchmidt( float3 v, float3 w ) {
    return v - dot( v, w ) * w;
}

/** Arvo's spherical triangle sampling ( 6.5.4, SampleSphericalTriangle ). The corners seen from p
 *  form a spherical triangle of area A = alpha + beta + gamma - pi. u.x picks the sub-triangle of
 *  area A' = u.x A that shares the corner a, which fixes its third corner c' on the arc a-c; u.y
 *  then picks a point on the arc b-c' uniformly in the remaining measure:
 *
 *    cos theta = 1 - u.y ( 1 - c' . b ),   w = cos theta b + sin theta normalize( c' - ( c' . b ) b )
 *
 *  The direction w is intersected with the triangle for barycentrics ( b0, b1, b2 ); pdf = 1 / A. */
float3 SampleSphericalTriangle( float3 p0, float3 p1, float3 p2, float3 p, float2 u, out float pdf ) {
    pdf = 0.0;
    float3 a = normalize( p0 - p );
    float3 b = normalize( p1 - p );
    float3 c = normalize( p2 - p );

    float3 nab = cross( a, b );
    float3 nbc = cross( b, c );
    float3 nca = cross( c, a );

    if ( dot( nab, nab ) == 0.0 || dot( nbc, nbc ) == 0.0 || dot( nca, nca ) == 0.0 ) {
        return float3( 0.0 );
    }

    nab = normalize( nab );
    nbc = normalize( nbc );
    nca = normalize( nca );

    // The spherical triangle's interior angles are the angles between its edge planes.
    float alpha = acos( clamp( dot( nab, -nca ), -1.0, 1.0 ) );
    float beta = acos( clamp( dot( nbc, -nab ), -1.0, 1.0 ) );
    float gamma = acos( clamp( dot( nca, -nbc ), -1.0, 1.0 ) );

    float areaPlusPi = alpha + beta + gamma;
    float sampledPlusPi = lerp( kPi, areaPlusPi, u.x );
    float area = areaPlusPi - kPi;
    pdf = area <= 0.0 ? 0.0 : 1.0 / area;

    // Find cos beta' of the sub-triangle's corner at b, then its corner c' on the arc a-c.
    float cosAlpha = cos( alpha );
    float sinAlpha = sin( alpha );
    float sinPhi = sin( sampledPlusPi ) * cosAlpha - cos( sampledPlusPi ) * sinAlpha;
    float cosPhi = cos( sampledPlusPi ) * cosAlpha + sin( sampledPlusPi ) * sinAlpha;
    float k1 = cosPhi + cosAlpha;
    float k2 = sinPhi - sinAlpha * dot( a, b );
    float cosBp = ( k2 + ( k2 * cosPhi - k1 * sinPhi ) * cosAlpha ) / ( ( k2 * sinPhi + k1 * cosPhi ) * sinAlpha );
    cosBp = clamp( cosBp, -1.0, 1.0 );
    float sinBp = SafeSqrtOneMinusSquare( cosBp );
    float3 cp = cosBp * a + sinBp * normalize( GramSchmidt( c, a ) );

    float cosTheta = 1.0 - u.y * ( 1.0 - dot( cp, b ) );
    float sinTheta = SafeSqrtOneMinusSquare( cosTheta );
    float3 w = cosTheta * b + sinTheta * normalize( GramSchmidt( cp, b ) );

    // Barycentrics of the ray p + t w against the triangle ( Moller-Trumbore ).
    float3 e1 = p1 - p0;
    float3 e2 = p2 - p0;
    float3 s1 = cross( w, e2 );
    float divisor = dot( s1, e1 );

    if ( divisor == 0.0 ) {
        return float3( 1.0 / 3.0 );
    }

    float invDivisor = 1.0 / divisor;
    float3 s = p - p0;
    float b1 = clamp( dot( s, s1 ) * invDivisor, 0.0, 1.0 );
    float b2 = clamp( dot( w, cross( s, e1 ) ) * invDivisor, 0.0, 1.0 );

    if ( b1 + b2 > 1.0 ) {
        float sum = b1 + b2;
        b1 /= sum;
        b2 /= sum;
    }

    return float3( 1.0 - b1 - b2, b1, b2 );
}
