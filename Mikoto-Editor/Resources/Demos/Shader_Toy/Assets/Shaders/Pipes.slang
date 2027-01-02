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

// Truchet tiles: every square has the same two quarter circles, turned by chance, and the lines meet anyway.

#include "ShaderToy.slang"

static const float PI = 3.14159265;

float getChance( vec2 cell ) {
    return fract( sin( dot( cell, vec2( 41.37, 289.1 ) ) ) * 43758.5453 );
}

// x: how far the nearest pipe is. y: how far along it, from 0 to 1 in each tile.
vec2 findPipe( vec2 p ) {
    vec2 cell = floor( p );
    vec2 q = fract( p ) - 0.5;
    bool isTurned = getChance( cell ) > 0.5;

    if ( isTurned ) {
        q.x = -q.x;
    }

    vec2 corner = q.x + q.y > 0.0 ? vec2( 0.5 ) : vec2( -0.5 );
    vec2 from = q - corner;
    float along = fract( atan( from.y, from.x ) / ( 0.5 * PI ) );

    // Neighbors run the other way, so that the pulses go on where tiles meet.
    bool isOdd = mod( cell.x + cell.y, 2.0 ) > 0.5;
    return vec2( abs( length( from ) - 0.5 ), isOdd != isTurned ? 1.0 - along : along );
}

vec3 drawLayer( vec2 p, float width, vec3 tint ) {
    vec2 pipe = findPipe( p );
    float pixel = fwidth( p.y );
    float body = smoothstep( width + pixel, width - pixel, pipe.x );
    float round = sqrt( max( 1.0 - ( pipe.x / width ) * ( pipe.x / width ), 0.0 ) );

    float pulse = pow( 0.5 + 0.5 * cos( 2.0 * PI * ( pipe.y - iTime * 0.6 ) ), 14.0 );
    vec3 metal = tint * ( 0.06 + 0.34 * round );
    vec3 glow = tint * pulse * ( body * ( 0.5 + 1.3 * round ) + 0.10 * exp( -12.0 * max( pipe.x - width, 0.0 ) ) );
    return metal * body + glow;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    // The pipes in front follow the mouse, the others less.
    vec2 look = vec2( sin( iTime * 0.13 ), cos( iTime * 0.17 ) ) * 0.4 - 1.7 * iDrag * vec2( iResolution.x / iResolution.y, 1.0 );

    vec3 color = vec3( 0.012, 0.014, 0.025 ) * ( 1.3 - 0.5 * length( p ) );

    // Three layers, the near ones larger and faster.
    color += drawLayer( p * 4.6 + look * 0.5 + vec2( iTime * 0.05, 7.0 ), 0.05, vec3( 0.16, 0.20, 0.42 ) );
    color = mix( color, vec3( 0.0 ), 0.25 );
    color += drawLayer( p * 2.9 + look * 1.1 + vec2( iTime * 0.09, 3.0 ), 0.075, vec3( 0.15, 0.50, 0.75 ) );
    vec3 front = drawLayer( p * 1.7 + look * 2.0 + vec2( iTime * 0.14, 0.0 ), 0.11, vec3( 1.0, 0.45, 0.16 ) );
    float covered = smoothstep( 0.11 + 0.01, 0.11, findPipe( p * 1.7 + look * 2.0 + vec2( iTime * 0.14, 0.0 ) ).x );
    color = color * ( 1.0 - covered ) + front;

    fragColor = vec4( pow( 1.0 - exp( -1.6 * color ), vec3( 0.4545 ) ), 1.0 );
}
