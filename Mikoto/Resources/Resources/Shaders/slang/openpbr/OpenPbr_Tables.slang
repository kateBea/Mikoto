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

#pragma once

#include "../base/Base.slang"
#include "../base/Memory_Helpers.slang"

// OpenPBR's precomputed tables ( OpenPbrTablesModule; material::OpenPbrTable order ), as Adobe's
// openpbr-bsdf reads them in texture mode, so the two agree exactly.
// https://github.com/adobe/openpbr-bsdf/blob/main/impl/openpbr_microfacet_multiple_scattering_data.h
//
// "Energy complement" is 1 - E( mu ): the share of light a single-scattering GGX lobe loses at a
// view cosine mu, because the microfacet model drops light that bounces more than once between
// facets. Multiple-scattering compensation gives it back as a second lobe scaled by it
// ( Kulla and Conty 2017; Turquin 2019 ), and OpenPBR's albedo scaling layers a coat or fuzz over
// what lies below with T^2 ( 1 - E_layer ).

static const uint OpenPbrTableIdealDielectricEnergyComplement = 0;       // 3D: IOR, alpha, mu
static const uint OpenPbrTableIdealDielectricAverageEnergyComplement = 1;// 2D: IOR, alpha
static const uint OpenPbrTableIdealDielectricReflectionRatio = 2;        // 2D: IOR, alpha
static const uint OpenPbrTableOpaqueDielectricEnergyComplement = 3;      // 3D: IOR, alpha, mu
static const uint OpenPbrTableOpaqueDielectricAverageEnergyComplement = 4;// 2D: IOR, alpha
static const uint OpenPbrTableIdealMetalEnergyComplement = 5;            // 2D: alpha, mu
static const uint OpenPbrTableIdealMetalAverageEnergyComplement = 6;     // 1D: alpha
static const uint OpenPbrTableFuzzLtc = 7;                               // 2D: mu, fuzz alpha
static const uint OpenPbrTableCount = 8;

// Entries per axis, and the IOR range: the lower half of the IOR axis holds IORs below one by
// their inverse, mirrored, the upper half IORs from one to OpenPbrTableIorMax.
static const uint OpenPbrTableSize = 32;
static const float OpenPbrTableIorMax = 2.5;

// Descriptor indices of the tables and their linear, clamped sampler.
struct OpenPbrTableBindings {
    uint mTables[OpenPbrTableCount];
    uint mSampler;
};

#if defined( OPENPBR_TABLES_IN_BUFFER )
// CPU checks compile the BSDF to C++, which has no textures: the tables come from one buffer of
// floats ( OpenPbrTables.bin's values ) and mTables holds each table's first float.
StructuredBuffer<float> openPbrTableValues;
#else
MKT_DECLARE_TEXTURE_SRV( Texture2D ) openPbrPlaneTables;
MKT_DECLARE_TEXTURE_SRV( Texture3D ) openPbrVolumeTables;
MKT_DECLARE_SAMPLERS openPbrTableSamplers;
#endif

// Fractional entry index along an axis.
float OpenPbrIorToIndex( float ior ) {
    const float halfSize = float( OpenPbrTableSize / 2 );
    const float halfLast = halfSize - 1.0;
    if ( ior < 1.0 ) {
        float fraction = ( 1.0 / ior - 1.0 ) / ( OpenPbrTableIorMax - 1.0 );
        return halfLast - fraction * halfLast;
    }
    float fraction = ( ior - 1.0 ) / ( OpenPbrTableIorMax - 1.0 );
    return halfSize + fraction * halfLast;
}

// The tables are uniform in perceptual roughness, sqrt( alpha ), and in mu.
float OpenPbrAlphaToIndex( float alpha ) {
    return sqrt( alpha ) * float( OpenPbrTableSize - 1 );
}

float OpenPbrCosineToIndex( float cosTheta ) {
    return cosTheta * float( OpenPbrTableSize - 1 );
}

// Index i lies on the centre of texel i, ( i + 0.5 ) / size; clamping stops at the edge centres
// so linear filtering never blends in the clamped border.
float OpenPbrIndexToCoordinate( float index ) {
    const float halfTexel = 0.5 / float( OpenPbrTableSize );
    return clamp( halfTexel + index / float( OpenPbrTableSize ), halfTexel, 1.0 - halfTexel );
}

#if defined( OPENPBR_TABLES_IN_BUFFER )
// Linear interpolation at a fractional entry index clamped to the first and last entries: what
// the texture path's texel-centre coordinates and clamped sampler give.
float OpenPbrBufferEntry( OpenPbrTableBindings bindings, uint table, uint3 entry, uint2 rowSizes ) {
    return openPbrTableValues[bindings.mTables[table] + ( entry.z * rowSizes.y + entry.y ) * rowSizes.x + entry.x];
}

float OpenPbrSamplePlane( OpenPbrTableBindings bindings, uint table, float2 index ) {
    // The metal's average is one row.
    uint rows = table == OpenPbrTableIdealMetalAverageEnergyComplement ? 1 : OpenPbrTableSize;
    float2 last = float2( OpenPbrTableSize - 1, rows - 1 );
    float2 position = clamp( index, float2( 0.0 ), last );
    uint2 lower = uint2( position );
    uint2 upper = min( lower + 1, uint2( last ) );
    float2 t = position - float2( lower );
    uint2 sizes = uint2( OpenPbrTableSize, rows );
    float bottom = lerp( OpenPbrBufferEntry( bindings, table, uint3( lower.x, lower.y, 0 ), sizes ), OpenPbrBufferEntry( bindings, table, uint3( upper.x, lower.y, 0 ), sizes ), t.x );
    float top = lerp( OpenPbrBufferEntry( bindings, table, uint3( lower.x, upper.y, 0 ), sizes ), OpenPbrBufferEntry( bindings, table, uint3( upper.x, upper.y, 0 ), sizes ), t.x );
    return lerp( bottom, top, t.y );
}

float OpenPbrSampleVolume( OpenPbrTableBindings bindings, uint table, float3 index ) {
    float3 position = clamp( index, float3( 0.0 ), float3( OpenPbrTableSize - 1 ) );
    uint3 lower = uint3( position );
    uint3 upper = min( lower + 1, uint3( OpenPbrTableSize - 1 ) );
    float3 t = position - float3( lower );
    uint2 sizes = uint2( OpenPbrTableSize );
    float result = 0.0;
    for ( uint corner = 0; corner < 8; ++corner ) {
        uint3 pick = uint3( corner & 1, ( corner >> 1 ) & 1, corner >> 2 );
        float3 weight = select( pick != 0, t, 1.0 - t );
        result += weight.x * weight.y * weight.z * OpenPbrBufferEntry( bindings, table, select( pick != 0, upper, lower ), sizes );
    }
    return result;
}

float3 OpenPbrFuzzLtc( OpenPbrTableBindings bindings, float cosTheta, float alpha ) {
    // Three floats per entry, rows by alpha.
    float2 position = clamp( float2( cosTheta, alpha ) * float( OpenPbrTableSize - 1 ), float2( 0.0 ), float2( OpenPbrTableSize - 1 ) );
    uint2 lower = uint2( position );
    uint2 upper = min( lower + 1, uint2( OpenPbrTableSize - 1 ) );
    float2 t = position - float2( lower );
    float3 corners[4];
    for ( uint corner = 0; corner < 4; ++corner ) {
        uint2 entry = uint2( ( corner & 1 ) != 0 ? upper.x : lower.x, ( corner & 2 ) != 0 ? upper.y : lower.y );
        uint first = bindings.mTables[OpenPbrTableFuzzLtc] + ( entry.y * OpenPbrTableSize + entry.x ) * 3;
        corners[corner] = float3( openPbrTableValues[first], openPbrTableValues[first + 1], openPbrTableValues[first + 2] );
    }
    return lerp( lerp( corners[0], corners[1], t.x ), lerp( corners[2], corners[3], t.x ), t.y );
}
#else
float OpenPbrSamplePlane( OpenPbrTableBindings bindings, uint table, float2 index ) {
    float2 uv = float2( OpenPbrIndexToCoordinate( index.x ), OpenPbrIndexToCoordinate( index.y ) );
    return openPbrPlaneTables[NonUniformResourceIndex( bindings.mTables[table] )].SampleLevel( openPbrTableSamplers[bindings.mSampler], uv, 0 ).r;
}

float OpenPbrSampleVolume( OpenPbrTableBindings bindings, uint table, float3 index ) {
    float3 uvw = float3( OpenPbrIndexToCoordinate( index.x ), OpenPbrIndexToCoordinate( index.y ), OpenPbrIndexToCoordinate( index.z ) );
    return openPbrVolumeTables[NonUniformResourceIndex( bindings.mTables[table] )].SampleLevel( openPbrTableSamplers[bindings.mSampler], uvw, 0 ).r;
}
#endif

// Past the tables' IOR range the opaque dielectric's lost energy is taken toward zero as F0 goes
// to one, where a perfect mirror loses nothing.
float OpenPbrF0FromIor( float ior ) {
    float r = ( ior - 1.0 ) / ( ior + 1.0 );
    return r * r;
}

float OpenPbrExtrapolatePastIorMax( float value, float ior ) {
    if ( ior <= OpenPbrTableIorMax && ior >= 1.0 / OpenPbrTableIorMax ) {
        return value;
    }
    const float f0Max = OpenPbrF0FromIor( OpenPbrTableIorMax );
    float progress = ( OpenPbrF0FromIor( ior ) - f0Max ) / ( 1.0 - f0Max );
    return ( 1.0 - progress ) * value;
}

// Each table's entries lie [x][y][z] with z contiguous, so the texture's u is the last index.

// 1 - E for a smooth-or-rough dielectric interface that reflects and transmits ( glass ).
float OpenPbrIdealDielectricEnergyComplement( OpenPbrTableBindings bindings, float ior, float alpha, float cosTheta ) {
    float3 index = float3( OpenPbrCosineToIndex( cosTheta ), OpenPbrAlphaToIndex( alpha ), OpenPbrIorToIndex( ior ) );
    return OpenPbrSampleVolume( bindings, OpenPbrTableIdealDielectricEnergyComplement, index );
}

// Its cosine-weighted average over mu.
float OpenPbrIdealDielectricAverageEnergyComplement( OpenPbrTableBindings bindings, float ior, float alpha ) {
    float2 index = float2( OpenPbrAlphaToIndex( alpha ), OpenPbrIorToIndex( ior ) );
    return OpenPbrSamplePlane( bindings, OpenPbrTableIdealDielectricAverageEnergyComplement, index );
}

// The share of the dielectric's compensated energy that reflects rather than transmits.
float OpenPbrIdealDielectricReflectionRatio( OpenPbrTableBindings bindings, float ior, float alpha ) {
    float2 index = float2( OpenPbrAlphaToIndex( alpha ), OpenPbrIorToIndex( ior ) );
    return OpenPbrSamplePlane( bindings, OpenPbrTableIdealDielectricReflectionRatio, index );
}

// 1 - E for the reflection of a dielectric over an opaque base ( the glossy-diffuse base ).
float OpenPbrOpaqueDielectricEnergyComplement( OpenPbrTableBindings bindings, float ior, float alpha, float cosTheta ) {
    float3 index = float3( OpenPbrCosineToIndex( cosTheta ), OpenPbrAlphaToIndex( alpha ), OpenPbrIorToIndex( ior ) );
    return OpenPbrExtrapolatePastIorMax( OpenPbrSampleVolume( bindings, OpenPbrTableOpaqueDielectricEnergyComplement, index ), ior );
}

float OpenPbrOpaqueDielectricAverageEnergyComplement( OpenPbrTableBindings bindings, float ior, float alpha ) {
    float2 index = float2( OpenPbrAlphaToIndex( alpha ), OpenPbrIorToIndex( ior ) );
    return OpenPbrExtrapolatePastIorMax( OpenPbrSamplePlane( bindings, OpenPbrTableOpaqueDielectricAverageEnergyComplement, index ), ior );
}

// 1 - E for a white ( F = 1 ) GGX conductor; the metal's colour scales the compensation.
float OpenPbrIdealMetalEnergyComplement( OpenPbrTableBindings bindings, float alpha, float cosTheta ) {
    float2 index = float2( OpenPbrCosineToIndex( cosTheta ), OpenPbrAlphaToIndex( alpha ) );
    return OpenPbrSamplePlane( bindings, OpenPbrTableIdealMetalEnergyComplement, index );
}

// Its average over mu, stored as one row.
float OpenPbrIdealMetalAverageEnergyComplement( OpenPbrTableBindings bindings, float alpha ) {
    float2 index = float2( OpenPbrAlphaToIndex( alpha ), 0.0 );
    return OpenPbrSamplePlane( bindings, OpenPbrTableIdealMetalAverageEnergyComplement, index );
}

// The fuzz lobe's LTC coefficients ( a, b, the albedo ) at a view cosine and fuzz alpha, from
// Zeltner, Burley and Chiang's fit of the volumetric sheen. The fit is a table sampled at entry
// centres, so its coordinates map [0, 1] onto the first to the last centre.
// https://github.com/tizian/ltc-sheen
#if !defined( OPENPBR_TABLES_IN_BUFFER )
float3 OpenPbrFuzzLtc( OpenPbrTableBindings bindings, float cosTheta, float alpha ) {
    const float scale = float( OpenPbrTableSize - 1 ) / float( OpenPbrTableSize );
    const float offset = 0.5 / float( OpenPbrTableSize );
    float2 uv = float2( cosTheta, alpha ) * scale + offset;
    return openPbrPlaneTables[NonUniformResourceIndex( bindings.mTables[OpenPbrTableFuzzLtc] )].SampleLevel( openPbrTableSamplers[bindings.mSampler], uv, 0 ).xyz;
}
#endif
