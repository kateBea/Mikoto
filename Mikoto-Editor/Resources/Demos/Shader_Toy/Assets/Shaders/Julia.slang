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

// A Julia set: every pixel jumps about by one rule, and its color says how soon it got away. Drag to bend the rule.

#include "ShaderToy.slang"

static const int JUMPS = 200;

vec3 getColor( vec2 p ) {
    float turn = 0.13 * iTime;
    vec2 rule = 0.7885 * vec2( cos( turn + 2.4 ), sin( turn + 2.4 ) ) + 0.25 * iDrag;

    float count = 0.0;
    float grows = 1.0;
    float near = 10.0;
    vec2 z = p;

    for ( int i = 0; i < JUMPS; ++i ) {
        grows *= 4.0 * dot( z, z );
        z = vec2( z.x * z.x - z.y * z.y, 2.0 * z.x * z.y ) + rule;
        near = min( near, dot( z, z ) );

        if ( dot( z, z ) > 400.0 ) {
            break;
        }

        count += 1.0;
    }

    float size = dot( z, z );

    // Inside, where the jumps never leave: the closer to the middle one of them came, the brighter.
    if ( size < 400.0 ) {
        return vec3( 0.05, 0.03, 0.12 ) + vec3( 0.25, 0.55, 0.95 ) * 0.6 * exp( -9.0 * sqrt( near ) );
    }

    // The jumps, without steps between them, and how far away the edge of the set is.
    float even = count - log2( log2( size ) * 0.5 );
    float away = 0.5 * sqrt( size / max( grows, 1e-20 ) ) * log( size );

    vec3 color = 0.5 + 0.5 * cos( 0.16 * even + vec3( 3.4, 4.2, 5.1 ) );
    color *= 0.25 + 0.75 * smoothstep( 2.0, 24.0, even );
    return color + vec3( 1.0, 0.75, 0.45 ) * 0.55 * exp( -70.0 * away ) * smoothstep( 5.0, 30.0, even );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec3 color = vec3( 0.0 );

    // Four places in every pixel, for smooth edges.
    for ( int i = 0; i < 4; ++i ) {
        vec2 shift = vec2( mod( float( i ), 2.0 ), floor( float( i ) * 0.5 ) ) * 0.5 - 0.25;
        color += getColor( 1.25 * ( 2.0 * ( fragCoord + shift ) - iResolution.xy ) / iResolution.y );
    }

    fragColor = vec4( pow( color * 0.25, vec3( 0.8 ) ), 1.0 );
}
