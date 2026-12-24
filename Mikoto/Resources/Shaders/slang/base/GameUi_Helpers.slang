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

// Game UI ( RmlUi ) records as the UI pass uploads them, mirrored by Ui/UiTypes.hh and
// GameUiModule: vertices in pixels, one record per draw, and the CSS gradients draws may use.

#pragma once

#include "Base.slang"
#include "GameUi_Clip.slang"
#include "Memory_Helpers.slang"

static const uint kGameUiNone = 0xFFFFFFFF;
static const uint kGameUiMaxStops = 16;

// GameUiDraw::mTextureFlags, as ui::kUiTexture*.
static const uint kGameUiTextureSrgb = 1;
static const uint kGameUiTexturePremultiply = 2;

// GameUiGradient::mFunction, as ui::UiGradientFunction.
static const uint kGameUiLinear = 0;
static const uint kGameUiRadial = 1;
static const uint kGameUiConic = 2;
static const uint kGameUiRepeatingLinear = 3;
static const uint kGameUiRepeatingRadial = 4;
static const uint kGameUiRepeatingConic = 5;

static const float kGameUiTwoPi = 6.28318530718;

struct GameUiVertex {
    float4 mPositionUv;// xy: pixels, zw: texture coordinates ( element position for gradients )
    uint mColor;       // premultiplied RGBA8, red lowest
    uint mPadding[3];
};

struct GameUiDraw {
    float4x4 mProjection;// the target's pixels to clip space: an orthographic screen, or a panel in the world
    float4x4 mTransform; // the element's transform in the target's pixels
    float4 mTranslation; // xy: pixels
    float4 mClip;        // min x, min y, max x, max y in the target's pixels
    uint mFirstIndex;
    uint mFirstVertex;
    uint mTexture;
    uint mTextureFlags;
    uint mGradient;
    uint mIndexCount;
    uint mClipLevel;// clip-mask shapes that must cover a pixel, 0 for none; for a shape, what it adds
    uint mPadding;
};

struct GameUiGradient {
    float4 mPoints;                          // xy: start or centre; zw: towards the end, inverse radius, or unit angle
    float4 mStopColors[kGameUiMaxStops];     // premultiplied
    float4 mStopPositions[kGameUiMaxStops / 4];
    uint mFunction;
    uint mStopCount;
    uint mPadding[2];
};

struct GameUiParameters {
    Pointer mVertices;
    Pointer mIndices;
    Pointer mDraws;
    Pointer mGradients;
    uint mDraw;
    uint mSamplerID;
    uint mClipMask;
};

MKT_DECLARE_PUSH_CONSTANT( GameUiParameters, parameters );

struct GameUiVaryings {
    float4 mPosition : SV_Position;
    float4 mColor : COLOR0;
    float2 mUv : TEXCOORD0;
    float2 mPixel : TEXCOORD1;// in the target, after the element's transform: tested against the clip
};

GameUiDraw LoadGameUiDraw() {
    return ( ( BufferReference<GameUiDraw> )parameters.mDraws )[parameters.mDraw];
}

float4 UnpackGameUiColor( uint color ) {
    return float4( color & 0xFF, ( color >> 8 ) & 0xFF, ( color >> 16 ) & 0xFF, color >> 24 ) / 255.0;
}

// IEC 61966-2-1 sRGB encoding: textures in sRGB formats sample as linear, the UI blends display values.
float3 GameUiLinearToSrgb( float3 value ) {
    return select( value <= 0.0031308, value * 12.92, 1.055 * pow( value, 1.0 / 2.4 ) - 0.055 );
}

float GameUiStopPosition( GameUiGradient gradient, uint index ) {
    return gradient.mStopPositions[index / 4][index % 4];
}

// The colour at t along the stops, eased between neighbours as RmlUi's reference backend does.
float4 MixGameUiStops( GameUiGradient gradient, float t ) {
    float4 color = gradient.mStopColors[0];

    for ( uint index = 1; index < gradient.mStopCount; ++index ) {
        float blend = smoothstep( GameUiStopPosition( gradient, index - 1 ), GameUiStopPosition( gradient, index ), t );
        color = lerp( color, gradient.mStopColors[index], blend );
    }

    return color;
}

// Where p ( the element position ) falls along the gradient, 0 at its start and 1 at its end:
// - linear: the projection of p - start on the start-to-end vector, over that vector's length squared;
// - radial: the distance from the centre in radii ( xy scaled by the inverse radius );
// - conic: the angle around the centre from the start angle, in turns.
float GameUiGradientT( GameUiGradient gradient, float2 p ) {
    float2 offset = p - gradient.mPoints.xy;
    float2 v = gradient.mPoints.zw;
    float t = 0;

    if ( gradient.mFunction == kGameUiLinear || gradient.mFunction == kGameUiRepeatingLinear ) {
        t = dot( v, offset ) / max( dot( v, v ), 1e-8 );
    } else if ( gradient.mFunction == kGameUiRadial || gradient.mFunction == kGameUiRepeatingRadial ) {
        t = length( v * offset );
    } else {
        // Rotate by the start angle ( v is its unit vector ), then measure from straight up.
        float2 rotated = float2( v.x * offset.x + v.y * offset.y, -v.y * offset.x + v.x * offset.y );
        t = 0.5 + atan2( -rotated.x, rotated.y ) / kGameUiTwoPi;
    }

    // Repeating gradients wrap t into the span of their first and last stop.
    if ( gradient.mFunction >= kGameUiRepeatingLinear ) {
        float first = GameUiStopPosition( gradient, 0 );
        float span = max( GameUiStopPosition( gradient, gradient.mStopCount - 1 ) - first, 1e-6 );
        t = first + ( t - first ) - span * floor( ( t - first ) / span );
    }

    return t;
}
