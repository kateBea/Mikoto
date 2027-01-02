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

// Conway's Game of Life. LifeBuffer.slang plays it; this only colors what it says. Hold the mouse to plant cells.

#include "ShaderToy.slang"

// In pixels of the buffer, as in LifeBuffer.slang.
static const float CELL = 5.0;

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 size = vec2( textureSize( iChannel0, 0 ) );
    vec2 at = fragCoord / iResolution.xy * size / CELL;
    vec2 cell = floor( at );
    vec4 state = texelFetch( iChannel0, ivec2( cell * CELL + 2.0 ), 0 );

    // x: alive. y: how long it has lived. z: how warm the place still is.
    vec2 away = abs( fract( at ) - 0.5 );
    float shape = smoothstep( 0.46, 0.36, max( away.x, away.y ) );
    vec3 young = vec3( 0.75, 1.0, 0.85 );
    vec3 old = vec3( 0.98, 0.50, 0.16 );
    vec3 living = mix( young, old, clamp( state.y, 0.0, 1.0 ) );

    vec3 color = vec3( 0.020, 0.026, 0.045 ) * ( 0.7 + 0.5 * shape );
    color += mix( vec3( 0.06, 0.16, 0.55 ), vec3( 0.10, 0.55, 0.62 ), state.z ) * state.z * shape * 0.75;
    color = mix( color, living, state.x * shape );

    // Light around the living: the same buffer, from a little farther away.
    vec3 glow = vec3( 0.0 );

    for ( int i = 0; i < 12; ++i ) {
        float angle = float( i ) * 2.4;
        float radius = 0.7 + 0.38 * float( i );
        vec2 near = ( at + radius * vec2( cos( angle ), sin( angle ) ) ) * CELL / size;
        glow += texture( iChannel0, near ).x * mix( young, old, 0.5 ) / ( 1.0 + radius );
    }

    color += glow * 0.045;
    fragColor = vec4( pow( color, vec3( 0.75 ) ), 1.0 );
}
