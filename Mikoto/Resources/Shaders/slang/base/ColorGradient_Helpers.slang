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

#ifndef MIKOTO_COLOR_GRADIENT_HELPERS
#define MIKOTO_COLOR_GRADIENT_HELPERS

static const uint kColorGradientStops = 8;
static const uint kGradientUvU = 0;
static const uint kGradientUvV = 1;
static const uint kGradientWorldX = 2;
static const uint kGradientWorldY = 3;
static const uint kGradientWorldZ = 4;
static const uint kGradientLifetime = 5;
static const uint kGradientDensity = 6;
static const uint kGradientDepth = 7;
static const uint kGradientLuminance = 8;

struct ColorGradientSettings {
    float4 mColors[kColorGradientStops];
    float4 mPositions[kColorGradientStops / 4];
    float4 mRange;
    uint4 mOptions;
};

// Colour at a coordinate. The coordinate is normalized to the authored range,
// u = ( x - lo ) / ( hi - lo ), then repeated ( frac ) or clamped. Stops are walked in order,
// each lerping towards its colour by saturate( ( u - p_prev ) / ( p - p_prev ) ); coincident
// stops make a hard step.
float4 EvaluateColorGradient( ColorGradientSettings gradient, float coordinate ) {
    float value = ( coordinate - gradient.mRange.x ) / max( gradient.mRange.y - gradient.mRange.x, 0.0001 );
    value = gradient.mOptions.w != 0 ? frac( value ) : saturate( value );

    float4 color = gradient.mColors[0];
    for ( uint stop = 1; stop < gradient.mOptions.z; ++stop ) {
        float previous = gradient.mPositions[( stop - 1 ) / 4][( stop - 1 ) % 4];
        float position = gradient.mPositions[stop / 4][stop % 4];
        float weight = position == previous ? ( value >= position ? 1.0 : 0.0 ) : saturate( ( value - previous ) / ( position - previous ) );
        color = lerp( color, gradient.mColors[stop], weight );
    }

    return color;
}

// The input the gradient is driven by, selected by mOptions.y ( kGradient* ).
float GetColorGradientCoordinate( ColorGradientSettings gradient, float2 uv, float3 worldPosition,
    float lifetime, float density, float depth, float luminance ) {
    switch ( gradient.mOptions.y ) {
        case kGradientUvV: {
            return uv.y;
        }
        case kGradientWorldX: {
            return worldPosition.x;
        }
        case kGradientWorldY: {
            return worldPosition.y;
        }
        case kGradientWorldZ: {
            return worldPosition.z;
        }
        case kGradientLifetime: {
            return lifetime;
        }
        case kGradientDensity: {
            return density;
        }
        case kGradientDepth: {
            return depth;
        }
        case kGradientLuminance: {
            return luminance;
        }
        default: {
            return uv.x;
        }
    }
}

// Multiplicative tint, blended in by the strength mRange.z.
float4 ApplyColorGradient( float4 color, ColorGradientSettings gradient, float coordinate ) {
    if ( gradient.mOptions.x == 0 ) {
        return color;
    }

    return lerp( color, color * EvaluateColorGradient( gradient, coordinate ), gradient.mRange.z );
}

#endif
