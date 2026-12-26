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

// Opacity shadow maps for hair ( Kim and Neumann, "Opacity Shadow Maps", EGSR 2001; Yuksel and
// Keyser, "Deep Opacity Maps", Eurographics 2008 ). Thin strands only partly block light, which a
// depth shadow map cannot store. Per sun cascade, HairModule renders:
//
//   - the nearest hair depth z_h toward the light ( a depth pass ), and
//   - the hair's optical depth tau = sum over strands of -ln( 1 - c ), with c a strand's coverage
//     of its texel ( additive ).
//
// A receiver at light depth z behind the hair ( z > z_h + bias ) sees T = exp( -tau ). The four
// texels around it are tested and weighted bilinearly, so shadows are soft and partial, and
// darker where the hair is denser. Receivers between the light and the hair stay lit. The camera's
// mHairShadow points at the record; 0 or no cascades means no hair shadow.

#pragma once

#include "Memory_Helpers.slang"
#include "BufferReference.slang"
#include "ShadowMap_Helpers.slang"
#include "ShadowLookup.slang"

static const uint kHairOpacityMaxCascades = 4;
static const float kHairOpacityDepthBias = 0.02;// Metres toward the light a receiver must be behind the hair.

struct HairOpacityRecord {
    uint64_t mShadowRecords;   // The light's ShadowRecord array ( ShadowMappingModule ).
    uint mRecord;              // The light's record.
    uint mCascadeCount;
    uint4 mOpticalDepth;       // SRV per cascade.
    uint4 mDepth;              // SRV per cascade.
};

struct HairOpacityLookup {
    uint mCascade;
    float2 mUv;
    float mReceiver;   // Light-space depth of the receiver.
    float mBias;       // kHairOpacityDepthBias in light depth units.
};

// The cascade and position of a world point in the light's maps; false outside every cascade.
bool FindHairOpacity( HairOpacityRecord record, float3 world, float viewDepth, out HairOpacityLookup lookup ) {
    lookup = (HairOpacityLookup)0;

    if ( record.mCascadeCount == 0 ) {
        return false;
    }

    uint metadataOffset = record.mRecord * sizeof( ShadowRecord ) + ShadowMetadataOffset;
    ShadowMetadata metadata = LoadBufferValue<ShadowMetadata>( record.mShadowRecords, metadataOffset );
    uint cascades = min( record.mCascadeCount, metadata.mFaceCount );

    if ( cascades == 0 || viewDepth <= 0 || viewDepth > metadata.mCascadeSplits[cascades - 1] ) {
        return false;
    }

    uint cascade = 0;
    while ( cascade + 1 < cascades && viewDepth > metadata.mCascadeSplits[cascade] ) {
        ++cascade;
    }

    float4x4 matrix = LoadBufferValue<float4x4>( record.mShadowRecords, record.mRecord * sizeof( ShadowRecord ) + cascade * sizeof( float4x4 ) );
    float4 projected = mul( matrix, float4( world, 1 ) );
    float3 ndc = projected.xyz / projected.w;

    lookup.mCascade = cascade;
    lookup.mUv = ndc.xy * float2( .5, -.5 ) + .5;
    lookup.mReceiver = ndc.z;
    lookup.mBias = kHairOpacityDepthBias * length( matrix[2].xyz );

    return all( lookup.mUv >= 0 ) && all( lookup.mUv <= 1 ) && ndc.z >= 0 && ndc.z <= 1;
}

uint GetHairOpacityTexture( uint4 textures, uint cascade ) {
    return cascade == 0 ? textures.x : cascade == 1 ? textures.y : cascade == 2 ? textures.z : textures.w;
}

// T = exp( -sum_i w_i tau_i [ z > z_h,i + bias ] ) over the four texels around the lookup, w_i bilinear.
float ResolveHairOpacity( HairOpacityLookup lookup, Texture2D<float4> opticalDepth, Texture2D<float4> depth ) {
    uint width;
    uint height;
    opticalDepth.GetDimensions( width, height );

    int2 last = int2( width, height ) - 1;
    float2 texel = lookup.mUv * float2( width, height ) - .5;
    int2 base = int2( floor( texel ) );
    float2 blend = texel - float2( base );
    float tau = 0;

    for ( uint corner = 0; corner < 4; ++corner ) {
        int2 offset = int2( corner & 1, corner >> 1 );
        int3 pixel = int3( clamp( base + offset, int2( 0, 0 ), last ), 0 );
        float weight = ( offset.x != 0 ? blend.x : 1 - blend.x ) * ( offset.y != 0 ? blend.y : 1 - blend.y );

        if ( lookup.mReceiver > depth.Load( pixel ).r + lookup.mBias ) {
            tau += weight * opticalDepth.Load( pixel ).r;
        }
    }

    return exp( -tau );
}

// How much of the sun hair lets through to a surface. @p recordAddress is CameraInfo::mHairShadow.
float SampleHairShadow<TMaps : IShadowMaps>( TMaps maps, uint64_t recordAddress, LightInfo light, float3 world, float viewDepth ) {
    if ( recordAddress == 0 || light.mActiveLightType != LIGHT_TYPE_DIRECTIONAL ) {
        return 1.0;
    }

    HairOpacityRecord hair = LoadBufferValue<HairOpacityRecord>( recordAddress, 0 );
    HairOpacityLookup lookup;
    if ( int( hair.mRecord ) != light.mShadowIndex || !FindHairOpacity( hair, world, viewDepth, lookup ) ) {
        return 1.0;
    }

    return ResolveHairOpacity( lookup, maps.GetMap( GetHairOpacityTexture( hair.mOpticalDepth, lookup.mCascade ) ),
        maps.GetMap( GetHairOpacityTexture( hair.mDepth, lookup.mCascade ) ) );
}
