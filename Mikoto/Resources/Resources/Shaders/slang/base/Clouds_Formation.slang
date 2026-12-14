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

// Signed distances of seeded cloud formations: a tapered body smooth-unioned with ellipsoid
// lobes and cut by a flat base. They give the coarse silhouette before noise erodes it.
//
// Seeded primitive clusters follow the modelling structure of Cumulus ( Ruben Aryo, MIT ),
// reimplemented for Mikoto's metric, weather and bindless fields.
// https://github.com/rubenaryo/Cumulus
// Distance functions: Quilez, "Distance functions" and "Smooth minimum".
// https://iquilezles.org/articles/distfunctions/
// https://iquilezles.org/articles/smin/

#pragma once

#include "Clouds_Noise.slang"

static const float kCloudTau = 6.2831853;
static const float kCloudEpsilonDistance = 1e-6;// Keeps divisions finite at a centre or a zero-length axis.

// Polynomial smooth union over smoothing radius k:
//
//   h = saturate( 0.5 + 0.5 ( b - a ) / k ),   d = lerp( b, a, h ) - k h ( 1 - h )
//
// The blend joins billows without a crease where they meet.
float CloudSmoothUnionSdf( float a, float b, float radius ) {
    float blend = saturate( 0.5 + 0.5 * ( b - a ) / radius );

    return lerp( b, a, blend ) - radius * blend * ( 1 - blend );
}

// Approximate ellipsoid distance with k0 = | p / r | and k1 = | p / r^2 |:  d = k0 ( k0 - 1 ) / k1.
// At the centre, where k1 vanishes, it is minus the smallest radius.
float CloudEllipsoidSdf( float3 p, float3 radius ) {
    float k0 = length( p / radius );
    float k1 = length( p / ( radius * radius ) );

    return k1 > kCloudEpsilonDistance ? k0 * ( k0 - 1 ) / k1 : -min( radius.x, min( radius.y, radius.z ) );
}

// Capsule whose radius tapers from start to end: project onto the segment,
// t = saturate( ( p - a ).( b - a ) / | b - a |^2 ), then subtract lerp( r_a, r_b, t ). Exact for
// equal radii, a close approximation otherwise.
float CloudTaperedSegmentSdf( float3 p, float3 start, float3 end, float startRadius, float endRadius ) {
    float3 axis = end - start;
    float t = saturate( dot( p - start, axis ) / max( dot( axis, axis ), kCloudEpsilonDistance ) );

    return length( p - lerp( start, end, t ) ) - lerp( startRadius, endRadius, t );
}

// Relative thickness of a formation by cloud form: 0 to 2 thickens the body from stratus to
// cumulus, 2 to 3 flattens it into a thin cirrus sheet.
static const float kCloudThinThickness = 0.10;
static const float kCloudThickThickness = 0.44;
static const float kCloudSheetThickness = 0.09;
static const float kCloudReferenceThickness = 0.36;// Thickness drawn without vertical scaling.
static const float2 kCloudVerticalScaleRange = float2( 0.2, 1.2 );

// Body: a horizontal capsule along a random axis, 1.2 radii long, tapering 0.65 to 0.48.
static const float kCloudBodyHalfLength = 0.6;
static const float2 kCloudBodyRadii = float2( 0.65, 0.48 );

// Lobes: five ellipsoids on a ring of 0.8 radii, 0.42 to 0.8 radii large, blended over 0.12 radii.
static const uint kCloudLobeCount = 5u;
static const uint kCloudLobeSeed = 31u;
static const uint kCloudLobeSeedStride = 7u;
static const float kCloudLobeRing = 0.8;
static const float2 kCloudLobeHeight = float2( -0.1, 0.75 );// Offset plus random range, in radii.
static const float2 kCloudLobeRadius = float2( 0.42, 0.8 );
static const float kCloudLobeBlend = 0.12;
static const float kCloudBaseDepth = 0.85;// Flat base, in radii below the centre.

float CloudFormationSdf( float3 p, float2 center, float radius, float height, float form, uint seed, float3 random ) {
    float thickness = lerp( kCloudThinThickness, kCloudThickThickness, saturate( form * 0.5 ) );
    thickness = lerp( thickness, kCloudSheetThickness, saturate( form - 2 ) );

    float angle = random.z * kCloudTau;
    float3 axis = float3( cos( angle ), 0, sin( angle ) );
    float3 origin = float3( center.x, height, center.y );
    float vertical = clamp( thickness / kCloudReferenceThickness, kCloudVerticalScaleRange.x, kCloudVerticalScaleRange.y );

    // The body is drawn in a vertically scaled space; scaling the distance back by
    // min( vertical, 1 ) keeps it a lower bound.
    float3 query = p - origin;
    query.y /= vertical;

    float body = CloudTaperedSegmentSdf( query, -axis * radius * kCloudBodyHalfLength, axis * radius * kCloudBodyHalfLength,
        radius * kCloudBodyRadii.x, radius * kCloudBodyRadii.y ) * min( vertical, 1 );

    for ( uint lobe = 0; lobe < kCloudLobeCount; ++lobe ) {
        float lobeAngle = kCloudTau * ( float( lobe ) / kCloudLobeCount + random.x );
        float lobeRandom = CloudFormationRandom( seed + kCloudLobeSeed + lobe * kCloudLobeSeedStride );
        float3 lobeCenter = origin + float3( cos( lobeAngle ) * radius * kCloudLobeRing,
            radius * ( kCloudLobeHeight.x + lobeRandom * kCloudLobeHeight.y ) * vertical, sin( lobeAngle ) * radius * kCloudLobeRing );
        float lobeRadius = radius * lerp( kCloudLobeRadius.x, kCloudLobeRadius.y, lobeRandom );

        body = CloudSmoothUnionSdf( body, CloudEllipsoidSdf( p - lobeCenter, float3( lobeRadius, lobeRadius * vertical, lobeRadius ) ),
            radius * kCloudLobeBlend );
    }

    return max( body, height - radius * kCloudBaseDepth * vertical - p.y );
}
