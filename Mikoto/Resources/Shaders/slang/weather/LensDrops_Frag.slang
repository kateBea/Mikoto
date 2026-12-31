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

// Rain on the lens: drops that sit, run down and dry, each a small lens that shows the scene upside down.

#include "base/Weather.slang"

struct Parameters {
    uint mSource;
    uint mSampler;
    float mAmount;// 0 to 1
    float mTime;
    float mAspect;
    float mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) images;
MKT_DECLARE_SAMPLERS imageSamplers;

struct FSInput {
    float2 mUv : TEXCOORD0;
    float4 mPosition : SV_Position;
};

// The slope and thickness of one layer of drops.
float3 GetDropLayer( float2 place, float cells, uint seed ) {
    float2 scaled = place * cells;
    int2 middle = int2( floor( scaled ) );
    float3 drops = float3( 0.0 );

    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            int2 cell = middle + int2( x, y );
            float period = lerp( 3.0, 9.0, WeatherHash( cell, seed ) );
            float life = parameters.mTime / period + WeatherHash( cell, seed + 1u );
            uint drop = uint( int( floor( life ) ) );
            float age = frac( life );

            if ( WeatherHash( cell, seed + 2u + drop * 13u ) > parameters.mAmount * 0.7 ) {
                continue;
            }

            // Large ones get too heavy and run.
            float size = lerp( 0.12, 0.42, pow( WeatherHash( cell, seed + 3u + drop ), 3.0 ) ) * smoothstep( 0.0, 0.03, age ) * smoothstep( 1.0, 0.6, age );
            float run = size > 0.25 ? 2.5 * max( age - 0.3, 0.0 ) * ( size - 0.25 ) * 6.0 : 0.0;
            float2 centre = float2( cell ) + 0.2 + 0.6 * float2( WeatherHash( cell, seed + 4u + drop ), WeatherHash( cell, seed + 5u + drop ) ) + float2( 0.0, run );
            float2 offset = scaled - centre;
            offset.y *= 1.0 - 0.35 * saturate( run * 4.0 );
            float distance = length( offset ) / max( size, 1e-4 );

            if ( distance < 1.0 ) {
                float height = sqrt( 1.0 - distance * distance );
                drops = height > drops.z ? float3( offset / max( size, 1e-4 ), height ) : drops;
            }
        }
    }

    return drops;
}

[shader( "fragment" )]
float4 main( FSInput input ) : SV_Target0 {
    SamplerState sampler = imageSamplers[parameters.mSampler];
    Texture2D<float4> image = images[parameters.mSource];
    float2 place = input.mUv * float2( parameters.mAspect, 1.0 );
    float3 large = GetDropLayer( place, 9.0, 200u );
    float3 small = GetDropLayer( place, 28.0, 400u );
    float3 drop = large.z > 0.0 ? large : small;
    float4 behind = image.SampleLevel( sampler, input.mUv, 0.0 );

    if ( drop.z <= 0.0 ) {
        return behind;
    }

    // The nearer to its edge, the farther to the other side one sees through a drop.
    float2 bend = -drop.xy * ( large.z > 0.0 ? 0.11 : 0.05 );
    float3 seen = image.SampleLevel( sampler, clamp( input.mUv + bend, 0.002, 0.998 ), 0.0 ).rgb;
    float rim = smoothstep( 0.0, 0.35, drop.z );
    return float4( lerp( behind.rgb, seen * lerp( 0.55, 1.0, rim ), smoothstep( 0.0, 0.15, drop.z ) ), behind.a );
}
