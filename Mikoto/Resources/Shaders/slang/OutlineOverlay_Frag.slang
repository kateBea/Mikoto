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

// Draws the outlines over the final image, from each pixel's distance to the nearest edge.

#pragma once

#include "base/Camera_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/Outline_Helpers.slang"

// Matches OutlineModule::RegisterOverlay.
struct DrawParams {
    Pointer mStyles;
    Pointer mCamera;
    uint mSeeds;
    uint mSilhouette;
    uint mSceneDepth;
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float> ) depths;

float LoadSceneDepth( int2 pixel, int2 dimensions ) {
    return depths[parameters.mSceneDepth].Load( int3( clamp( pixel, int2( 0 ), dimensions - 1 ), 0 ) );
}

// The smaller of the two one-sided differences: the other one may cross the surface's border.
float GetSlope( float previous, float center, float next ) {
    float before = center - previous;
    float after = next - center;
    return abs( before ) < abs( after ) ? before : after;
}

// Whether the surface under a pixel of the line stands in front of the edge the line belongs to.
// The line lies beside its actor, where the floor under a character's feet is nearer than the
// feet without hiding them. So the two are compared at the same place: the surface is continued
// to the edge as a plane, and a plane's depth is linear on the screen,
//
//   z( e ) = z( p ) + dz/dx ( e_x - p_x ) + dz/dy ( e_y - p_y )
//
// The floor meets the feet there; a wall is still in front of them.
bool IsBehindSurface( float2 position, float2 edge, float edgeDistance, int2 dimensions ) {
    int2 pixel = int2( position );
    float depth = LoadSceneDepth( pixel, dimensions );
    if ( depth >= 1.0f ) {
        return false;
    }

    float2 slope = float2(
        GetSlope( LoadSceneDepth( pixel - int2( 1, 0 ), dimensions ), depth, LoadSceneDepth( pixel + int2( 1, 0 ), dimensions ) ),
        GetSlope( LoadSceneDepth( pixel - int2( 0, 1 ), dimensions ), depth, LoadSceneDepth( pixel + int2( 0, 1 ), dimensions ) ) );
    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCamera )[0];
    float surfaceDistance = CameraDistanceFromDepth( camera, saturate( depth + dot( slope, edge - position ) ) );
    return surfaceDistance + GetOccluderGap( edgeDistance ) < edgeDistance;
}

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    int2 pixel = int2( position.xy );
    float2 encoded = textures[parameters.mSeeds].Load( int3( pixel, 0 ) ).rg;
    if ( !IsOutlineSeedValid( encoded ) ) {
        discard;
    }

    uint width;
    uint height;
    textures[parameters.mSeeds].GetDimensions( width, height );
    float2 dimensions = float2( width, height );
    float2 nearest = DecodeOutlineSeed( encoded, dimensions );

    // The group and style of the edge come from the mask under its seed.
    int2 edgePixel = clamp( int2( nearest ), int2( 0 ), int2( dimensions ) - 1 );
    OutlineMask edge = DecodeOutlineMask( textures[parameters.mSilhouette].Load( int3( edgePixel, 0 ) ) );
    OutlineMask here = DecodeOutlineMask( textures[parameters.mSilhouette].Load( int3( pixel, 0 ) ) );
    if ( edge.mGroup == 0u ) {
        discard;
    }

    // A line lies outside its own group and under higher ones: it shows on the part of the
    // pixel they leave free. Lower groups don't hide it.
    float exposed = here.mGroup >= edge.mGroup ? 1.0f - here.mCoverage : 1.0f;
    OutlineStyle style = LoadBufferValue<OutlineStyle>( parameters.mStyles, edge.mStyle * sizeof( OutlineStyle ) );

    // Coverage from the distance d to the edge, with a one-pixel antialiased fringe ( Golus ):
    // alpha = colour.a * saturate( width - d + 1 ).
    float distance = length( position.xy - nearest );
    float alpha = style.mColor.a * saturate( style.mWidth - distance + 1.0f ) * GetOutlineFade( style.mFade, style.mWidth, distance ) * exposed;

    // Hidden where the edge is, or where something in front covers the line beside it.
    if ( style.mBehindObjects < 1.0f && alpha > 0.0f &&
         ( edge.mDistance <= 0.0f || IsBehindSurface( position.xy, nearest, edge.mDistance, int2( dimensions ) ) ) ) {
        alpha *= style.mBehindObjects;
    }

    if ( alpha <= 0.0f ) {
        discard;
    }

    return float4( style.mColor.rgb, alpha );
}
