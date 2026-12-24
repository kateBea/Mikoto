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

// The sky as PBRT v4's ImageInfiniteLight ( 12.5.3 ): its radiance, tabulated over the sphere in an
// equal-area square ( 3.8.3 ), drives a PiecewiseConstant2D ( A.5.1, A.5.2 ) that samples sky
// directions in proportion to their brightness, so a bright sun in an HDR map is found by light
// sampling instead of by chance.
//
// The table is rebuilt every frame from EvaluateEnvironmentRadiance, so atmospheres, cubemaps and
// panoramas all work and nothing goes stale. Three dispatches of one ray-generation shader fill
// it: the cells ( N x N ), each row's conditional distribution ( N ) and the marginal ( 1 ).
//
// The equal-area map makes du dv = d omega / ( 4 pi ), so a cell density p( u, v ) becomes the
// solid-angle density p( omega ) = p( u, v ) / ( 4 pi ). A fraction of samples stays uniform: the
// table holds cell averages, and the defensive mix keeps every direction's pdf positive.

#pragma once

#include "Scattering.slang"

// Cells per side of the equal-area square ( mirrors kEnvironmentDistributionSize ).
static const uint kEnvironmentSize = 128;

// Stratified radiance samples per cell side when filling the table.
static const uint kEnvironmentCellSamples = 4;

// The defensive share of uniform sphere sampling ( keeps pdf > 0 where the table rounds to zero ).
static const float kEnvironmentUniformFraction = 0.1;

static const float kInvFourPi = 1.0 / ( 4.0 * kPi );

// Float offsets of the table's parts in the distribution buffer.
static const uint kEnvironmentFunctionOffset = 0;
static const uint kEnvironmentConditionalOffset = kEnvironmentFunctionOffset + kEnvironmentSize * kEnvironmentSize;
static const uint kEnvironmentRowIntegralOffset = kEnvironmentConditionalOffset + kEnvironmentSize * ( kEnvironmentSize + 1 );
static const uint kEnvironmentMarginalOffset = kEnvironmentRowIntegralOffset + kEnvironmentSize;
static const uint kEnvironmentIntegralOffset = kEnvironmentMarginalOffset + kEnvironmentSize + 1;
static const uint kEnvironmentFloatCount = kEnvironmentIntegralOffset + 1;

// The same buffer carries the media around the camera after the table ( see
// PathTracing_Environment_RayGen ): a count, then the stack's materials ( outermost first ).
static const uint kCameraMediaOffset = kEnvironmentFloatCount;

// The map's pole is world +Y ( the engine's up ): local ( x, y, z ) is world ( x, z, y ).
float3 SkyLocalToWorld( float3 v ) { return float3( v.x, v.z, v.y ); }
float3 SkyWorldToLocal( float3 v ) { return float3( v.x, v.z, v.y ); }

float CopySign( float magnitude, float sign ) { return sign < 0.0 ? -abs( magnitude ) : abs( magnitude ); }

/** EqualAreaSquareToSphere ( Clarberg, 3.8.3 ): the square is folded into an octahedron whose
 *  rings of constant |u| + |v| are circles of constant z; with r = 1 - | 1 - ( |u| + |v| ) |,
 *
 *    z = sign( 1 - |u| - |v| ) ( 1 - r^2 ),   phi = ( ( |v| - |u| ) / r + 1 ) pi / 4,
 *    ( x, y ) = r sqrt( 2 - r^2 ) ( cos phi, sin phi ) with the signs of ( u, v ). */
float3 EqualAreaSquareToSphere( float2 p ) {
    float u = 2.0 * p.x - 1.0;
    float v = 2.0 * p.y - 1.0;
    float up = abs( u );
    float vp = abs( v );
    float signedDistance = 1.0 - ( up + vp );
    float r = 1.0 - abs( signedDistance );
    float phi = ( r == 0.0 ? 1.0 : ( vp - up ) / r + 1.0 ) * kPi / 4.0;
    float z = CopySign( 1.0 - r * r, signedDistance );
    float planar = r * sqrt( max( 0.0, 2.0 - r * r ) );
    return SkyLocalToWorld( float3( CopySign( cos( phi ), u ) * planar, CopySign( sin( phi ), v ) * planar, z ) );
}

// The inverse ( EqualAreaSphereToSquare ), with phi = 2 / pi atan( min / max ) exactly.
float2 EqualAreaSphereToSquare( float3 world ) {
    float3 d = SkyWorldToLocal( world );
    float x = abs( d.x );
    float y = abs( d.y );
    float r = sqrt( max( 0.0, 1.0 - abs( d.z ) ) );
    float a = max( x, y );
    float b = a == 0.0 ? 0.0 : min( x, y ) / a;
    float phi = atan( b ) * 2.0 / kPi;
    phi = x < y ? 1.0 - phi : phi;

    float v = phi * r;
    float u = r - v;

    if ( d.z < 0.0 ) {
        float swap = u;
        u = 1.0 - v;
        v = 1.0 - swap;
    }

    return float2( 0.5 * ( CopySign( u, d.x ) + 1.0 ), 0.5 * ( CopySign( v, d.y ) + 1.0 ) );
}

float LoadSkyValue( uint64_t table, uint index ) {
    return LoadBufferValue<float>( table, index * sizeof( float ) );
}

/** PiecewiseConstant1D::Sample ( A.5.1 ) over n cells whose normalized CDF starts at `cdf`:
 *  the cell o with cdf[ o ] <= u < cdf[ o + 1 ], and the position within it. */
float SampleSkyCdf( uint64_t table, uint cdf, float u, out uint cell ) {
    uint low = 0;
    uint high = kEnvironmentSize;

    while ( low + 1 < high ) {
        uint middle = ( low + high ) / 2;

        if ( LoadSkyValue( table, cdf + middle ) <= u ) {
            low = middle;
        }
        else {
            high = middle;
        }
    }

    cell = low;
    float start = LoadSkyValue( table, cdf + low );
    float width = LoadSkyValue( table, cdf + low + 1 ) - start;
    float offset = width > 0.0 ? ( u - start ) / width : 0.5;
    return ( float( low ) + saturate( offset ) ) / float( kEnvironmentSize );
}

// p( u, v ) of the table alone ( PiecewiseConstant2D::PDF ): f( u, v ) / integral.
float GetSkyTablePDF( uint64_t table, float2 uv ) {
    float integral = LoadSkyValue( table, kEnvironmentIntegralOffset );

    if ( integral <= 0.0 ) {
        return 1.0;
    }

    uint2 cell = min( uint2( uv * float( kEnvironmentSize ) ), uint2( kEnvironmentSize - 1 ) );
    return LoadSkyValue( table, kEnvironmentFunctionOffset + cell.y * kEnvironmentSize + cell.x ) / integral;
}

/** Solid-angle density of sky direction w under the defensive mixture. */
float GetSkyDirectionPDF( uint64_t table, float3 w ) {
    float tablePdf = table != 0 ? GetSkyTablePDF( table, EqualAreaSphereToSquare( w ) ) : 1.0;
    return ( kEnvironmentUniformFraction + ( 1.0 - kEnvironmentUniformFraction ) * tablePdf ) * kInvFourPi;
}

/** A sky direction: uniform with probability kEnvironmentUniformFraction, from the table
 *  otherwise ( marginal row, then the row's conditional column ). */
float3 SampleSkyDirection( uint64_t table, float choose, float2 u, out float pdf ) {
    float2 uv;

    if ( table == 0 || choose < kEnvironmentUniformFraction || LoadSkyValue( table, kEnvironmentIntegralOffset ) <= 0.0 ) {
        uv = u;
    }
    else {
        uint row;
        uint column;
        uv.y = SampleSkyCdf( table, kEnvironmentMarginalOffset, u.y, row );
        uv.x = SampleSkyCdf( table, kEnvironmentConditionalOffset + row * ( kEnvironmentSize + 1 ), u.x, column );
    }

    float3 w = EqualAreaSquareToSphere( uv );
    pdf = GetSkyDirectionPDF( table, w );
    return w;
}
