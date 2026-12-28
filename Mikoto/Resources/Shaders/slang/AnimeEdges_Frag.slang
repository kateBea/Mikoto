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

// The outline of drawn characters and the light on their edges, over the finished picture. Both multiply it, so they take the
// texture's color and the light of the place with them, in raster and path tracing alike. The pixel belongs to
// the nearer of two surfaces, where a gap in the distance opens beside it.

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/AnimeShading.slang"
#include "base/Memory_Helpers.slang"
#include "base/SurfaceGuides.slang"

struct Parameters {
    Pointer mCamera;
    uint mOutline;
    uint mColor;
    uint mNormal;
    uint mDistance;
    uint mHasOutlines;// the Renderer panel's switch for all of them
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_STRUCTURED_SRV buffers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) images;

static const uint kDirections = 8;
static const uint kMostRings = 4;
static const float kWidthHeight = 1080.0;// the picture that widths are given for

// Farther away than this many pixels to a metre ( in a picture of 1080 lines ), lines get thinner.
static const float kFullWidthScale = 350.0;

// Metres between two surfaces that make a line.
static const float kOutlineGap = 0.006;
static const float kEdgeLightGap = 0.035;
static const float kSteepestSlope = 6.0;
static const float kFar = 1.0e6;

static const float kEdgeLightWidth = 0.0042;// metres
static const float kEdgeLightTurn = 0.55;   // from the viewer, at least
static const float kEdgeLightStrength = 0.76;
static const float kEdgeLightWhite = 0.12;  // added to the texture's color
static const float kLeastEdgeLightPixels = 0.75;

/** How far behind this surface the next one lies in a pixel beside it; nothing there is very far. */
float GetGap( int2 pixel, int2 size, float distance ) {
    // The border of the picture is no edge.
    if ( any( pixel < 0 ) || any( pixel >= size ) ) {
        return 0.0;
    }

    float other = images[parameters.mDistance].Load( int3( pixel, 0 ) ).r;
    if ( other <= 0.0 ) {
        return kFar;
    }

    // Eyes lie deeper than the lids, which makes no line.
    uint part;
    float edgeLight;
    bool isEye = GetGuideAnime( images[parameters.mColor].Load( int3( pixel, 0 ) ), part, edgeLight ) && part == AnimePartEyes;
    return isEye ? 0.0 : other - distance;
}

float GetOutline( int2 pixel, int2 size, float distance, float slope, float pixelSize, float width ) {
    static const float2 kWays[kDirections] = {
        float2( 1, 0 ), float2( -1, 0 ), float2( 0, 1 ), float2( 0, -1 ),
        float2( 0.7071, 0.7071 ), float2( -0.7071, 0.7071 ), float2( 0.7071, -0.7071 ), float2( -0.7071, -0.7071 )
    };

    uint rings = clamp( uint( ceil( width ) ), 1u, kMostRings );
    bool isWide = width > float( kMostRings );
    float edge = 0.0;

    for ( uint ring = 1; ring <= rings; ++ring ) {
        float radius = isWide ? width * float( ring ) / float( rings ) : float( ring );
        float share = isWide ? 1.0 : saturate( width - float( ring - 1 ) );
        float least = kOutlineGap + slope * radius * pixelSize;

        for ( uint way = 0; way < kDirections; ++way ) {
            float gap = GetGap( pixel + int2( round( kWays[way] * radius ) ), size, distance );
            edge = max( edge, share * smoothstep( least, least * 1.5, gap ) );
        }
    }

    return edge;
}

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 screen : SV_Position ) : SV_Target0 {
    int2 pixel = int2( screen.xy );
    float4 color = images[parameters.mColor].Load( int3( pixel, 0 ) );
    uint part;
    float edgeLight;
    if ( !GetGuideAnime( color, part, edgeLight ) ) {
        discard;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    int2 size = int2( camera.mScreenDimensions.xy );
    float distance = images[parameters.mDistance].Load( int3( pixel, 0 ) ).r;
    float3 normal = normalize( mul( ( float3x3 )camera.mViewMatrix, LoadGuideNormal( images[parameters.mNormal], pixel ) ) );
    float w = camera.mProjection[3][3] - camera.mProjection[3][2] * distance;
    float scale = 0.5 * camera.mScreenDimensions.y * abs( camera.mProjection[1][1] ) / max( w, 1e-3 );// pixels to a metre
    float across = length( normal.xy );
    float3 factor = float3( 1.0 );

    // Light on the edge, where the surface turns away from the viewer and something far lies behind it.
    float reach = kEdgeLightWidth * scale;
    if ( edgeLight > 0.0 && across > kEdgeLightTurn && reach > kLeastEdgeLightPixels ) {
        float2 way = float2( normal.x, -normal.y ) / across;
        float gap = GetGap( pixel + int2( round( way * max( reach, 1.0 ) ) ), size, distance );
        float amount = kEdgeLightStrength * edgeLight * smoothstep( kEdgeLightGap, kEdgeLightGap * 1.5, gap ) * saturate( reach );
        factor += amount * ( color.rgb + kEdgeLightWhite ) / max( color.rgb, kAnimeDarkestAlbedo );
    }

    float4 outline = images[parameters.mOutline].Load( int3( pixel, 0 ) );
    if ( parameters.mHasOutlines != 0 && outline.a > 0.0 ) {
        float width = outline.a * kContourWidthRange * min( camera.mScreenDimensions.y / kWidthHeight, scale / kFullWidthScale );
        float slope = min( across / max( abs( normal.z ), 1e-3 ), kSteepestSlope );
        factor = lerp( factor, outline.rgb * outline.rgb, GetOutline( pixel, size, distance, slope, 1.0 / scale, width ) );
    }

    if ( all( factor == 1.0 ) ) {
        discard;
    }

    return float4( factor, 1.0 );
}
