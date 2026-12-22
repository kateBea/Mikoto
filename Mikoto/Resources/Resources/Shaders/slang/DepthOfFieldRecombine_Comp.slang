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

static const float3 kInFocusColor = float3( 0.03, 0.03, 0.03 );
static const float3 kForegroundColor = float3( 0.05, 1.0, 0.15 );
static const float3 kBackgroundColor = float3( 0.05, 0.3, 1.0 );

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
        float amount = saturate( abs( coc ) / max( frame.mMaxRadius, 1.0 ) );
        dofOutputs[parameters.mOutput][thread.xy] = float4( lerp( kInFocusColor, coc < 0.0 ? kForegroundColor : kBackgroundColor, amount ), 1.0 );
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
