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

// A way through a tunnel of light that never ends. Close to its middle it is far away, so the ring you see says how far.

#include "ShaderToy.slang"

static const float SIDES = 8.0;

float getChance( vec2 cell ) {
    return fract( sin( dot( cell, vec2( 41.3, 289.1 ) ) ) * 45758.5453 );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;

    // The tunnel bends, more the farther away it is.
    vec2 bend = 0.35 * vec2( sin( iTime * 0.53 ), cos( iTime * 0.41 ) ) + 1.2 * iDrag;
    float near = clamp( length( p ), 0.0, 1.0 );
    p -= bend * ( 1.0 - near ) * ( 1.0 - near );

    float turn = 0.25 * iTime + 0.5 * sin( iTime * 0.17 );
    p = mat2( cos( turn ), sin( turn ), -sin( turn ), cos( turn ) ) * p;

    // With eight flat sides, not round.
    float angle = atan( p.y, p.x );
    float side = 6.2831 / SIDES;
    float within = mod( angle, side ) - 0.5 * side;
    float wall = floor( angle / side );
    float radius = length( p ) * cos( within ) + 0.0001;

    float way = 1.0 / radius + iTime * 2.6;
    float across = tan( within ) / tan( 0.5 * side );

    vec2 tile = vec2( wall, floor( way ) );
    vec2 inside = vec2( across, 2.0 * fract( way ) - 1.0 );

    // Frames of light, and panels that are switched on here and there.
    float soft = clamp( 0.02 / radius, 0.01, 0.6 );
    float line = max( smoothstep( 0.90 - soft, 0.97, abs( inside.x ) ), smoothstep( 0.88 - soft, 0.97, abs( inside.y ) ) );
    float beat = pow( 0.5 + 0.5 * sin( iTime * 2.2 - tile.y * 0.8 ), 6.0 );
    float lit = step( 0.72, getChance( tile + floor( iTime * 0.7 + getChance( tile ) ) ) );
    float panel = smoothstep( 0.78, 0.70, max( abs( inside.x ), abs( inside.y ) ) );

    vec3 tint = 0.5 + 0.5 * cos( 6.2831 * ( way * 0.045 + 0.06 * tile.x ) + vec3( 0.0, 2.0, 4.1 ) );
    vec3 color = vec3( 0.015, 0.018, 0.035 ) + tint * line * ( 0.45 + 1.8 * beat );
    color += tint.zxy * panel * lit * ( 0.5 + 0.3 * sin( inside.y * 40.0 ) );

    // Far away everything drowns in light.
    float fog = exp( -2.4 * radius );
    color = mix( color * smoothstep( 0.0, 0.25, radius ), vec3( 0.95, 0.85, 1.0 ) * ( 0.55 + 0.45 * tint ), fog * fog * 0.85 );
    fragColor = vec4( pow( color / ( 1.0 + 0.3 * color ), vec3( 0.75 ) ), 1.0 );
}
