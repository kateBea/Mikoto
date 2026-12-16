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

// The DBuffer: material decals ( a surface material evaluated in decal space ) composed per pixel
// before shading, as Unreal's and Unity HDRP's DBuffers do, here written by a compute pass
// ( DecalBuffer_Comp ) over the depth prepass. Raster only; shading reads it before the texture
// decals ( base/Decal_Helpers ).
//   https://dev.epicgames.com/documentation/en-us/unreal-engine/decal-materials-in-unreal-engine
//   https://docs.unity3d.com/Packages/com.unity.render-pipelines.high-definition@15.0/manual/Decal.html
//
// Decals i = 1..n, in sort order, each with weight w_i and value v_i, compose as layers over the
// surface value x:
//
//   x' = x * T + C,   T = prod_i ( 1 - w_i ),   C = sum_i v_i w_i prod_{j > i} ( 1 - w_j )
//
// so each channel keeps C and the coverage 1 - T. Occlusion multiplies ( prod_i lerp( 1, ao_i, w_i ) )
// and emission adds ( sum_i e_i w_i ), as in ApplyDecal. Normals compose in world space, so a decal's
// normal replaces the surface's detail under it rather than reorienting it ( RNM needs the shading
// normal, which the DBuffer pass does not have ).
//
// Planes, one entry per pixel each, rows from the top-left, one plane after another:
//   0  uint    colour C ( r, g, b ) and coverage, 8 bits each
//   1  uint2   normal C ( x, y, z ) and coverage, 16-bit floats
//   2  uint2   roughness C and coverage, metallic C and coverage, 8 bits each | occlusion, 16-bit float
//   3  uint2   emission ( r, g, b ), 16-bit floats

#pragma once

#include "Decal_Helpers.slang"
#include "Memory_Helpers.slang"

static const uint kDecalBufferPlaneBytes[4] = { 4, 8, 8, 8 };

struct DecalBufferEntry {
    float4 mColor;    // C, coverage
    float4 mNormal;   // C, coverage
    float4 mSurface;  // roughness C, roughness coverage, metallic C, metallic coverage
    float mOcclusion; // product
    float3 mEmission; // sum
};

DecalBufferEntry MakeEmptyDecalBufferEntry() {
    DecalBufferEntry entry;
    entry.mColor = float4( 0.0 );
    entry.mNormal = float4( 0.0 );
    entry.mSurface = float4( 0.0 );
    entry.mOcclusion = 1.0;
    entry.mEmission = float3( 0.0 );
    return entry;
}

// One layer over the composed ones: C' = C ( 1 - w ) + v w, coverage' = 1 - ( 1 - coverage )( 1 - w ).
float4 ComposeDecalLayer( float4 composed, float3 value, float weight ) {
    return float4( composed.rgb * ( 1.0 - weight ) + value * weight, 1.0 - ( 1.0 - composed.a ) * ( 1.0 - weight ) );
}

float2 ComposeDecalLayer( float2 composed, float value, float weight ) {
    return float2( composed.x * ( 1.0 - weight ) + value * weight, 1.0 - ( 1.0 - composed.y ) * ( 1.0 - weight ) );
}

uint64_t GetDecalBufferPlane( DecalFrame frame, uint plane ) {
    uint64_t pixels = uint64_t( frame.mBufferWidth ) * frame.mBufferHeight;
    uint64_t offset = 0;
    for ( uint index = 0; index < plane; ++index ) {
        offset += pixels * kDecalBufferPlaneBytes[index];
    }

    return frame.mDecalBuffer + offset;
}

uint PackHalf2( float2 value ) {
    return f32tof16( value.x ) | ( f32tof16( value.y ) << 16 );
}

float2 UnpackHalf2( uint value ) {
    return float2( f16tof32( value & 0xFFFFu ), f16tof32( value >> 16 ) );
}

void StoreDecalBufferEntry( DecalFrame frame, uint2 pixel, DecalBufferEntry entry ) {
    uint index = pixel.y * frame.mBufferWidth + pixel.x;
    float4 surface = saturate( entry.mSurface );

    StoreBufferValue<uint>( GetDecalBufferPlane( frame, 0 ), index * 4, PackUnorm4x8( saturate( entry.mColor ) ) );
    StoreBufferValue<uint2>( GetDecalBufferPlane( frame, 1 ), index * 8, uint2( PackHalf2( entry.mNormal.xy ), PackHalf2( entry.mNormal.zw ) ) );
    StoreBufferValue<uint2>( GetDecalBufferPlane( frame, 2 ), index * 8, uint2( PackUnorm4x8( surface ), PackHalf2( float2( entry.mOcclusion, 0.0 ) ) ) );
    StoreBufferValue<uint2>( GetDecalBufferPlane( frame, 3 ), index * 8, uint2( PackHalf2( entry.mEmission.xy ), PackHalf2( float2( entry.mEmission.z, 0.0 ) ) ) );
}

DecalBufferEntry LoadDecalBufferEntry( DecalFrame frame, uint2 pixel ) {
    uint index = pixel.y * frame.mBufferWidth + pixel.x;
    uint2 normal = LoadBufferValue<uint2>( GetDecalBufferPlane( frame, 1 ), index * 8 );
    uint2 surface = LoadBufferValue<uint2>( GetDecalBufferPlane( frame, 2 ), index * 8 );
    uint2 emission = LoadBufferValue<uint2>( GetDecalBufferPlane( frame, 3 ), index * 8 );

    DecalBufferEntry entry;
    entry.mColor = UnpackUnorm4x8( LoadBufferValue<uint>( GetDecalBufferPlane( frame, 0 ), index * 4 ) );
    entry.mNormal = float4( UnpackHalf2( normal.x ), UnpackHalf2( normal.y ) );
    entry.mSurface = UnpackUnorm4x8( surface.x );
    entry.mOcclusion = UnpackHalf2( surface.y ).x;
    entry.mEmission = float3( UnpackHalf2( emission.x ), UnpackHalf2( emission.y ).x );
    return entry;
}

// 8-bit unorm packing, x in the low byte.
uint PackUnorm4x8( float4 value ) {
    uint4 bytes = uint4( round( saturate( value ) * 255.0 ) );
    return bytes.x | ( bytes.y << 8 ) | ( bytes.z << 16 ) | ( bytes.w << 24 );
}

float4 UnpackUnorm4x8( uint value ) {
    return float4( value & 0xFFu, ( value >> 8 ) & 0xFFu, ( value >> 16 ) & 0xFFu, value >> 24 ) / 255.0;
}

// The material decals at a pixel over a surface, for the channels its material takes. Raster
// shading calls it before ApplyClusteredDecals; pixel is the render pixel ( SV_Position.xy ).
void ApplyDecalBuffer( uint64_t frameAddress, float2 pixel, uint channels, inout DecalSurface surface ) {
    if ( frameAddress == 0 || channels == 0 ) {
        return;
    }

    DecalFrame frame = LoadDecalFrame( frameAddress );
    uint2 texel = uint2( pixel );
    if ( frame.mMaterialDecals == 0 || frame.mDecalBuffer == 0 || any( texel >= uint2( frame.mBufferWidth, frame.mBufferHeight ) ) ) {
        return;
    }

    DecalBufferEntry entry = LoadDecalBufferEntry( frame, texel );

    if ( ( channels & kDecalChannelColor ) != 0 ) {
        surface.mBaseColor = surface.mBaseColor * ( 1.0 - entry.mColor.a ) + entry.mColor.rgb;
    }

    if ( ( channels & kDecalChannelNormal ) != 0 && entry.mNormal.w > 0.0 ) {
        float3 normal = surface.mNormal * ( 1.0 - entry.mNormal.w ) + entry.mNormal.xyz;
        surface.mNormal = dot( normal, normal ) > kDecalMinFade ? normalize( normal ) : surface.mNormal;
    }

    if ( ( channels & kDecalChannelRoughness ) != 0 ) {
        surface.mRoughness = surface.mRoughness * ( 1.0 - entry.mSurface.y ) + entry.mSurface.x;
    }

    if ( ( channels & kDecalChannelMetallic ) != 0 ) {
        surface.mMetallic = surface.mMetallic * ( 1.0 - entry.mSurface.w ) + entry.mSurface.z;
    }

    if ( ( channels & kDecalChannelOcclusion ) != 0 ) {
        surface.mOcclusion *= entry.mOcclusion;
    }

    if ( ( channels & kDecalChannelEmission ) != 0 ) {
        surface.mEmission += entry.mEmission;
    }
}

// The receiver's decal layers ride in the depth prepass colour's alpha ( ZPass_Frag,
// VisibilityBufferResolve_Comp ): a = layers / 255, exact in 8 bits.
float EncodeDecalReceiverLayers( uint layers ) {
    return float( layers & kDecalLayersAll ) / 255.0;
}

uint DecodeDecalReceiverLayers( float alpha ) {
    return uint( round( saturate( alpha ) * 255.0 ) );
}

// The depth prepass colour ( ZPass_Frag, TerrainDepth_Frag ): the view depth between the clip planes,
// inverted so near reads bright in the debug view, and the receiver's decal layers in alpha.
float4 GetDepthPrepassColor( float viewDepth, float2 planes, uint layers ) {
    float shade = abs( 1.0 - ( viewDepth - planes.x ) / ( planes.y - planes.x ) );
    return float4( shade.xxx, EncodeDecalReceiverLayers( layers ) );
}
