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

// The water of Ripples.slang. x: how high it stands. y: how high it stood a frame ago.

#include "ShaderToyBuffer.slang"

float getChance( vec2 cell ) {
    return fract( sin( dot( cell, vec2( 127.1, 311.7 ) ) ) * 43758.5453 );
}

float getWater( vec2 at ) {
    return texture( iChannel0, at / iResolution.xy ).x;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = fragCoord / iResolution.y;
    vec2 state = texelFetch( iChannel0, ivec2( fragCoord ), 0 ).xy;

    // A place is pulled to the height of its neighbors, and swings past it.
    float around = getWater( fragCoord + vec2( 1.5, 0.0 ) ) + getWater( fragCoord - vec2( 1.5, 0.0 ) ) + getWater( fragCoord + vec2( 0.0, 1.5 ) ) + getWater( fragCoord - vec2( 0.0, 1.5 ) );
    float next = ( 0.5 * around - state.y ) * 0.992;

    // Rain, a drop every now and then.
    float wide = iResolution.x / iResolution.y;

    for ( int i = 0; i < 2; ++i ) {
        float beat = iTime * ( 0.9 + 0.37 * float( i ) ) + 0.5 * float( i );
        vec2 place = vec2( wide * getChance( vec2( floor( beat ), 1.0 + float( i ) ) ), getChance( vec2( floor( beat ), 5.0 + float( i ) ) ) );
        next -= 0.30 * smoothstep( 0.022, 0.0, length( p - place ) ) * step( fract( beat ), 0.05 );
    }

    if ( iMouse.z > 0.0 ) {
        next -= 0.10 * smoothstep( 0.030, 0.0, length( p - iMouse.xy / iResolution.y ) );
    }

    fragColor = vec4( clamp( next, -1.0, 1.0 ), state.x, 0.0, 1.0 );
}
