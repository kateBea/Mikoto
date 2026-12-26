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

// How large the picture needs a material's textures ( TextureRequests in TextureRequestModule.hh ).
// One word per material: 0 when nothing shows it, else one more than the power of two of the size,
// in texels per unit of UV, at which a texel of its most finely read map is no larger than a pixel.

#pragma once

#include "BufferReference.slang"
#include "MaterialParameters.slang"

static const uint kTextureRequestMaximumMaterials = 16384;// TextureRequests::kMaximumMaterials
static const uint kTextureRequestLargestPower = 14;       // asset::Texture::kWholeSize

// One pixel of each block this wide and high asks per frame ( kPixelBlock in TextureRequestModule.cc ).
static const uint kTextureRequestBlock = 4;

// Hardware reads a stretched footprint along its short side up to this ratio.
static const float kTextureRequestAnisotropy = 16.0;

// The pixel of a block whose turn it is: every one once in sixteen frames, neighbours in time apart.
uint2 GetTextureRequestPixel( uint frame ) {
    uint turn = ( frame * 7 ) % ( kTextureRequestBlock * kTextureRequestBlock );
    return uint2( turn % kTextureRequestBlock, turn / kTextureRequestBlock );
}

float GetTextureFootprint( float2 dx, float2 dy ) {
    float a = length( dx );
    float b = length( dy );
    return max( min( a, b ), max( a, b ) / kTextureRequestAnisotropy );
}

// The derivatives are the mesh's sets with the material's UV transform applied.
void RequestMaterialTextures( uint64_t requests, uint index, MaterialParameters material,
    float2 uv0Dx, float2 uv0Dy, float2 uv1Dx, float2 uv1Dy ) {
    if ( requests == 0 || index >= kTextureRequestMaximumMaterials ) {
        return;
    }

    float footprint = 0.0;
    for ( uint map = 0; map < MaterialTextureMapCount; ++map ) {
        if ( GetMaterialTexture( material, map ) < 0 ) {
            continue;
        }

        bool second = GetMaterialUvSet( material, map ) != 0;
        TextureTransformRows transform = LoadMaterialTextureTransform( material, map );
        float size = GetTextureFootprint( GetTextureTransformGradient( transform, second ? uv1Dx : uv0Dx ),
            GetTextureTransformGradient( transform, second ? uv1Dy : uv0Dy ) );
        footprint = footprint == 0.0 ? size : min( footprint, size );
    }

    // No texture, or a triangle whose UVs are all the same point.
    if ( !( footprint > 0.0 ) ) {
        return;
    }

    uint step = 1 + uint( clamp( ceil( -log2( footprint ) ), 0.0, float( kTextureRequestLargestPower ) ) );

    // Most pixels of a frame ask for what an earlier one has asked for.
    if ( LoadRWBufferValue<uint>( requests, index * sizeof( uint ) ) < step ) {
        InterlockedMaxBufferUint( requests, index * sizeof( uint ), step );
    }
}

// Behind the materials, in the requests of rays: a bit for each group of clusters in the world that they want.
static const uint kClusterRequestOffset = kTextureRequestMaximumMaterials * sizeof( uint );

void RequestClusterGroup( uint64_t requests, uint group ) {
    uint place = kClusterRequestOffset + ( group / 32 ) * sizeof( uint );
    uint bit = 1u << ( group % 32 );

    if ( ( LoadRWBufferValue<uint>( requests, place ) & bit ) == 0 ) {
        InterlockedOrBufferUint( requests, place, bit );
    }
}
