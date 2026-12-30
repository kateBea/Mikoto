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

// Puts the sharp scene, its slight blur and the blurred layers together at full resolution.

#include "base/DepthOfField.slang"

struct Parameters {
    Pointer mFrame;
    uint mColor;
    uint mDepth;
    uint mHalf;// half-resolution colour and CoC
    uint mTiles;
    uint mForeground;
    uint mBackground;
    uint mHoleFill;
    uint mOutput;
    uint mEnabled;
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

// The fill is interpolated from half-resolution pixels, some of them outside the foreground and
// empty. This share of it is enough to go by.
static const float kSolidFill = 0.25;

// The visualized picture: black where it is sharp, green before the focus and blue behind it.
static const float3 kForegroundColor = float3( 0.05, 1.0, 0.15 );
static const float3 kBackgroundColor = float3( 0.05, 0.3, 1.0 );
static const float3 kFocusPlaneColor = float3( 1.0, 0.45, 0.05 );

// Below a radius of one pixel nothing looks blurred.
static const float kSharpRadius = 1.0;

// Two neighbours on one surface differ by less than this, in pixels of radius.
static const float kSurfaceStep = 1.0;

// How much of the scene shows through, so that things can be told apart.
static const float kSharpShade = 0.12;
static const float kBlurredShade = 0.65;

// A half-resolution layer at a full-resolution pixel, bilinear.
float4 SampleLayer( uint image, float2 halfPixel ) {
    int2 origin = int2( floor( halfPixel ) );
    float2 fraction = halfPixel - float2( origin );
    float4 sum = 0.0;

    for ( uint tap = 0; tap < kBilinearTapCount; ++tap ) {
        int2 delta = int2( tap & 1, tap >> 1 );
        float2 weight = lerp( 1.0 - fraction, fraction, float2( delta ) );
        sum += DofLoad( image, origin + delta ) * weight.x * weight.y;
    }

    return sum;
}

// The background, favouring half-resolution pixels as blurred as this one: a sharp edge in front
// takes no blur from beside it.
float4 SampleBackground( float2 halfPixel, float coc ) {
    int2 origin = int2( floor( halfPixel ) );
    float2 fraction = halfPixel - float2( origin );
    float4 sum = 0.0;
    float total = 0.0;

    for ( uint tap = 0; tap < kBilinearTapCount; ++tap ) {
        int2 delta = int2( tap & 1, tap >> 1 );
        float2 bilinear = lerp( 1.0 - fraction, fraction, float2( delta ) );
        float other = 2.0 * DofLoad( parameters.mHalf, origin + delta ).a;
        float weight = bilinear.x * bilinear.y / ( 1.0 + abs( max( other, 0.0 ) - max( coc, 0.0 ) ) );
        sum += DofLoad( parameters.mBackground, origin + delta ) * weight;
        total += weight;
    }

    return sum / max( total, 1e-5 );
}

// Blur too small for the half-resolution layers, from every full-resolution neighbour whose disk
// reaches the pixel.
float3 GatherFocus( int2 pixel, float3 color, float coc, DofFrame frame ) {
    float3 sum = 0.0;
    float total = 0.0;

    for ( int y = -kDofFocusReach; y <= kDofFocusReach; ++y ) {
        for ( int x = -kDofFocusReach; x <= kDofFocusReach; ++x ) {
            int2 offset = int2( x, y );

            if ( dot( offset, offset ) > kDofFocusReach * kDofFocusReach ) {
                continue;
            }

            float other = GetFullCoC( DofLoad( parameters.mDepth, pixel + offset ).x, frame );
            float radius = abs( other );

            if ( radius >= float( kDofFocusReach ) ) {
                continue;
            }

            float distance = length( float2( offset ) ) * LoadNeighbourInverseRadius( parameters.mFrame, other < 0.0 ? offset : -offset );
            float reaches = GetIntersection( max( radius, 0.5 ), distance, 1.0 );
            // Surfaces behind this one stay behind it.
            float front = saturate( 1.0 - max( other - coc, 0.0 ) / max( abs( coc ), 1.0 ) );
            float weight = reaches * front / max( radius * radius, 0.25 );
            sum += DofClampColor( DofLoad( parameters.mColor, pixel + offset ).rgb ) * weight;
            total += weight;
        }
    }

    return total > 0.0 ? sum / total : color;
}

// Whether the plane in focus passes between a pixel and its neighbours.
bool IsFocusPlane( int2 pixel, float coc, DofFrame frame ) {
    static const int2 kNeighbours[2] = { int2( 1, 0 ), int2( 0, 1 ) };

    for ( uint index = 0; index < 2; ++index ) {
        float other = GetFullCoC( DofLoad( parameters.mDepth, pixel + kNeighbours[index] ).x, frame );

        if ( ( coc < 0.0 ) != ( other < 0.0 ) && abs( coc - other ) < kSurfaceStep ) {
            return true;
        }
    }

    return false;
}

// The blur in colors. They grow with the logarithm of the radius, because 2 and 4 pixels are as far
// apart to the eye as 20 and 40.
float3 GetBlurColor( int2 pixel, float3 scene, float coc, DofFrame frame ) {
    if ( IsFocusPlane( pixel, coc, frame ) ) {
        return kFocusPlaneColor;
    }

    float radius = abs( coc );
    float light = GetLuminance( scene ) * frame.mExposure;
    float shade = light / ( light + 0.18 );
    float amount = saturate( log2( max( radius / kSharpRadius, 1.0 ) ) / log2( max( frame.mMaxRadius / kSharpRadius, 2.0 ) ) );

    if ( radius <= kSharpRadius ) {
        return shade * kSharpShade;
    }

    // Starts well above black: the border of what is sharp must show.
    float3 color = coc < 0.0 ? kForegroundColor : kBackgroundColor;
    return color * lerp( 0.2, 1.0, amount ) * lerp( 1.0, 2.0 * shade, kBlurredShade );
}

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    DofFrame frame = LoadBufferValue<DofFrame>( parameters.mFrame, 0 );

    if ( any( thread.xy >= uint2( frame.mWidth, frame.mHeight ) ) ) {
        return;
    }

    int2 pixel = int2( thread.xy );
    float4 scene = DofLoad( parameters.mColor, pixel );

    if ( parameters.mEnabled == 0 ) {
        dofOutputs[parameters.mOutput][thread.xy] = scene;
        return;
    }

    float coc = GetFullCoC( DofLoad( parameters.mDepth, pixel ).x, frame );

    if ( frame.mVisualize != 0 ) {
        dofOutputs[parameters.mOutput][thread.xy] = float4( GetBlurColor( pixel, scene.rgb, coc, frame ), 1.0 );
        return;
    }

    float4 tile = DofLoad( parameters.mTiles, pixel / int( 2 * kDofTileSize ) );

    if ( max( -tile.x, tile.w ) <= kDofFocusRadius ) {
        dofOutputs[parameters.mOutput][thread.xy] = scene;
        return;
    }

    // Two full-resolution pixels per half-resolution one, also when the size is odd.
    float2 halfPixel = ( float2( pixel ) + 0.5 ) * 0.5 - 0.5;
    float3 color = abs( coc ) < float( kDofFocusReach ) ? GatherFocus( pixel, scene.rgb, coc, frame ) : scene.rgb;

    if ( coc > kDofLayerFadeStart ) {
        float far = GetLayerWeight( coc );
        float4 background = SampleBackground( halfPixel, coc );
        color = color * ( 1.0 - far * background.a ) + background.rgb * far;
    }
    else if ( -coc > kDofLayerFadeEnd ) {
        // The blurred foreground replaces this pixel; where it thins out, the fill shows instead.
        float hidden = smoothstep( kDofLayerFadeEnd, float( kDofFocusReach ), -coc );
        float4 fill = SampleLayer( parameters.mHoleFill, halfPixel );
        color = lerp( color, fill.rgb / max( fill.a, 1e-5 ), hidden * saturate( fill.a / kSolidFill ) );
    }

    float4 foreground = SampleLayer( parameters.mForeground, halfPixel );
    color = foreground.rgb + color * ( 1.0 - saturate( foreground.a ) );
    dofOutputs[parameters.mOutput][thread.xy] = float4( DofClampColor( color ), scene.a );
}
