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

// Outline styles, the outline's silhouette, and the jump flood's seeds. A seed is an encoded
// pixel position; a reserved invalid value tells empty pixels from genuine edges.

#pragma once

// Matches renderer::OutlineStyle.
struct OutlineStyle {
    float4 mColor;
    float mWidth; // pixels
    float mBehindObjects; // share of the opacity left where something is in front
    float mFade; // share of the opacity that is gone where the line ends
    float mPadding;
};

// What is left of a line's opacity at a distance from its edge. The curve is flat at both ends, so that neither
// where it starts nor where it stops shows as an edge.
float GetOutlineFade( float fade, float width, float distance ) {
    return 1.0f - fade * smoothstep( 0.0f, 1.0f, saturate( distance / width ) );
}

// What the silhouette holds for a pixel. Groups count from 1, higher ones draw over lower ones;
// 0 is the background.
struct OutlineMask {
    float mCoverage;
    uint mGroup;
    uint mStyle;
    float mDistance; // from the camera, in metres; 0 where something hides the group

    __init( float coverage, uint group, uint style ) {
        mCoverage = coverage;
        mGroup = group;
        mStyle = style;
        mDistance = 0.0f;
    }
};

// An outlined actor's number in the actor mask ( OutlineModule::PackActor ).
OutlineMask UnpackOutlineActor( uint value ) {
    return OutlineMask( 0.0f, value >> 16, value & 0xFFFFu );
}

// Half floats hold every integer up to 2048, and distances to 1 part in 2048.
static const float kMaxOutlineDistance = 65504.0f;

float4 EncodeOutlineMask( OutlineMask mask ) {
    return float4( mask.mCoverage, float( mask.mGroup ), float( mask.mStyle ), min( mask.mDistance, kMaxOutlineDistance ) );
}

OutlineMask DecodeOutlineMask( float4 texel ) {
    OutlineMask mask = OutlineMask( texel.x, uint( texel.y ), uint( texel.z ) );
    mask.mDistance = texel.w;
    return mask;
}

// How far in front something has to be to hide an outline: kMin metres plus kRelative of the
// distance d. Less than that is the actor's own surface, or the floor its soles sink into.
//
//   tolerance( d ) = kMin + kRelative d
static const float kMinOccluderGap = 0.05f;
static const float kRelativeOccluderGap = 0.005f;

float GetOccluderGap( float distance ) {
    return kMinOccluderGap + kRelativeOccluderGap * distance;
}

// Ben Golus's RG16_SNORM encoding reserves y == -1 exclusively for invalid seeds.
// Valid positions may have a negative x or y, so testing either coordinate < 0 is incorrect.
// Source: https://gist.github.com/bgolus/a18c1a3fc9af2d73cc19169a809eb195
static const float kOutlineSnormLimit = 32766.0f / 32767.0f;
static const float2 kOutlineEncodeOffset = float2( 1.0f, kOutlineSnormLimit );
static const float2 kOutlineEncodeScale = float2( 2.0f, 1.0f + kOutlineSnormLimit );
static const float2 kInvalidOutlineSeed = float2( -1.0f );

bool IsOutlineSeedValid( float2 encoded ) {
    return encoded.y != -1.0f;
}

// Pixel position p in [ 0, size ] to RG16_SNORM:
//
//   x' = 2 p_x / w - 1              in [ -1, 1 ]
//   y' = ( 1 + s ) p_y / h - s      in [ -s, 1 ],  s = 32766 / 32767
//
// so y' never reaches -1, which stays reserved for invalid seeds.
float2 EncodeOutlineSeed( float2 pixelPosition, float2 dimensions ) {
    // SV_Position and decoded coordinates both use pixel centers at (x + 0.5, y + 0.5).
    // Clamp subpixel offsets at screen boundaries before writing to the normalized format.
    return clamp( pixelPosition, float2( 0.0f ), dimensions ) / dimensions *
        kOutlineEncodeScale - kOutlineEncodeOffset;
}

// Inverse of EncodeOutlineSeed, for distance comparisons in jump flooding and composition.
float2 DecodeOutlineSeed( float2 encoded, float2 dimensions ) {
    return ( encoded + kOutlineEncodeOffset ) * dimensions / kOutlineEncodeScale;
}
