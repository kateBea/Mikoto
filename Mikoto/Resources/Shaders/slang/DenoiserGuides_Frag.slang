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

// The denoisers' noisy picture and its guides, made visible ( PresentationModule ).

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

struct Parameters {
    uint mTexture;
    uint mSampler;
    uint mMode;
};
struct Input {
    float2 mUv : TEXCOORD0;
};

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kNoisyColor = 0;
static const uint kNormalRoughness = 3;
static const uint kDepth = 4;
static const uint kMotion = 5;
static const uint kRoughness = 6;
static const float kMotionRangePixels = 32.0;
static const float kNearDepth = 2.0;// meters: as bright as it gets

[shader( "fragment" )]
float4 main( Input input ) : SV_Target0 {
    float4 value = textures[parameters.mTexture].SampleLevel( samplers[parameters.mSampler], input.mUv, 0 );
    float3 color = value.rgb;
    if ( parameters.mMode == kNormalRoughness ) {
        color = value.xyz * .5 + .5;
    }
    else if ( parameters.mMode == kRoughness ) {
        color = float3( value.w );
    }
    else if ( parameters.mMode == kDepth ) {
        color = float3( saturate( kNearDepth / max( value.x, kNearDepth ) ) );
    }
    else if ( parameters.mMode == kMotion ) {
        color = float3( .5 + value.xy / kMotionRangePixels, .5 );
    }
    else {
        if ( parameters.mMode == kNoisyColor ) {
            color = max( color, 0 ) / ( 1.0 + max( color, 0 ) );
        }
        color = pow( max( color, 0 ), float3( 1.0 / 2.2 ) );
    }
    return float4( color, 1 );
}
