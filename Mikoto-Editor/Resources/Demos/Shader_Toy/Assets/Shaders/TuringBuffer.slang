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

// The two substances of Turing.slang, in x and y. Where both meet, x becomes y; x is always poured in, and y runs out.
// ( The model of Gray and Scott. )

#include "ShaderToyBuffer.slang"

float getChance( vec2 cell ) {
    return fract( sin( dot( cell, vec2( 127.1, 311.7 ) ) ) * 43758.5453 );
}

vec2 getMix( vec2 at ) {
    return texture( iChannel0, at / iResolution.xy ).xy;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = fragCoord / iResolution.y;
    vec2 here = getMix( fragCoord );

    if ( iFrame == 0 ) {
        // Drops here and there, and a little of everything else.
        vec2 cell = floor( fragCoord / 44.0 );
        vec2 away = fract( fragCoord / 44.0 ) - 0.3 - 0.4 * vec2( getChance( cell ), getChance( cell + 4.0 ) );
        float drop = step( 0.55, getChance( cell + 9.0 ) ) * smoothstep( 0.24, 0.18, length( away ) );
        fragColor = vec4( 1.0 - 0.5 * drop, 0.5 * drop, 0.0, 1.0 );
        return;
    }

    // What flows in from eight places around. Farther away, the pattern is larger.
    vec2 e = vec2( 1.5, 0.0 );
    vec2 flow = -here;
    flow += 0.20 * ( getMix( fragCoord + e.xy ) + getMix( fragCoord - e.xy ) + getMix( fragCoord + e.yx ) + getMix( fragCoord - e.yx ) );
    flow += 0.05 * ( getMix( fragCoord + e.xx ) + getMix( fragCoord - e.xx ) + getMix( fragCoord + vec2( e.x, -e.x ) ) + getMix( fragCoord - vec2( e.x, -e.x ) ) );

    // Worms at one side, spots at the other, and the place for each wanders.
    float side = 0.5 + 0.5 * sin( p.x * 1.9 + 1.3 * sin( p.y * 2.0 + iTime * 0.03 ) + iTime * 0.05 );
    float feed = mix( 0.0545, 0.0380, side );
    float drain = mix( 0.0620, 0.0630, side );

    float meets = here.x * here.y * here.y;
    here.x += 1.0 * flow.x - meets + feed * ( 1.0 - here.x );
    here.y += 0.5 * flow.y + meets - ( feed + drain ) * here.y;

    if ( iMouse.z > 0.0 ) {
        float brush = smoothstep( 0.035, 0.020, length( p - iMouse.xy / iResolution.y ) );
        here = mix( here, vec2( 0.45, 0.45 ), brush * 0.5 );
    }

    fragColor = vec4( clamp( here, 0.0, 1.0 ), 0.0, 1.0 );
}
