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

// What a night vision device shows. The post-process material Night Vision uses it, and a volume in the dark room turns it on.

#include "Mikoto.slang"

struct NightVision : IScreenEffect {
    [Color] float3 tint = float3( 0.25, 1, 0.35 );
    [Range( 1, 200 )] float gain = 25;
    [Range( 0, 1 )] float noise = 0.25;
    [Range( 0, 2 )] float edges = 0.8;
    [Range( 0.2, 1 )] float opening = 0.52;

    float GetNoise( float2 pixel ) {
        const float2 place = floor( pixel / 2 ) + frac( GetTime() * 7.13 ) * 517;
        return frac( sin( dot( place, float2( 12.9898, 78.233 ) ) ) * 43758.547 );
    }

    // Where the depth jumps, something ends.
    float GetEdge( ScreenEffectInput input ) {
        const float2 step = 1.5 / input.size;
        const float middle = input.SampleDepth( input.uv );
        const float sides = input.SampleDepth( input.uv + float2( step.x, 0 ) ) + input.SampleDepth( input.uv - float2( step.x, 0 ) );
        const float ends = input.SampleDepth( input.uv + float2( 0, step.y ) ) + input.SampleDepth( input.uv - float2( 0, step.y ) );

        return saturate( abs( sides + ends - 4 * middle ) / middle * 6 );
    }

    float4 Apply( ScreenEffectInput input ) {
        const float light = dot( input.SampleColor( input.uv ).rgb, float3( 0.3, 0.6, 0.1 ) );

        // The tube gives everything about the same brightness, and hisses where there is little.
        float shown = light * gain;
        shown = shown / ( 1 + shown );
        shown += ( GetNoise( input.pixel ) - 0.5 ) * noise * ( 1.2 - shown );
        shown += GetEdge( input ) * edges * 0.35;

        const float2 middle = ( input.uv - 0.5 ) * float2( input.size.x / input.size.y, 1 );
        const float glass = 1 - smoothstep( opening * 0.9, opening, length( middle ) );
        const float lines = 0.92 + 0.08 * sin( input.pixel.y * 1.6 );

        return float4( tint * max( shown, 0 ) * lines * glass, 1 );
    }
};
