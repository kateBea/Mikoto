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

// The Mandelbrot set, in and out again. Each picture holds the one before it, a little smaller. Drag to look around.

#include "ShaderToy.slang"

static const int JUMPS = 420;

// A place at the edge of the set, where the spirals go on for as long as the numbers are fine enough.
static const vec2 PLACE = vec2( -0.743643887, 0.131825904 );

vec3 getColor( vec2 c ) {
    vec2 z = vec2( 0.0 );
    vec2 grows = vec2( 0.0 );
    float count = 0.0;
    float size = 0.0;

    for ( int i = 0; i < JUMPS; ++i ) {
        grows = 2.0 * vec2( z.x * grows.x - z.y * grows.y, z.x * grows.y + z.y * grows.x ) + vec2( 1.0, 0.0 );
        z = vec2( z.x * z.x - z.y * z.y, 2.0 * z.x * z.y ) + c;
        size = dot( z, z );

        if ( size > 1000.0 ) {
            break;
        }

        count += 1.0;
    }

    if ( size < 1000.0 ) {
        return vec3( 0.0 );
    }

    float even = max( count - log2( log2( size ) * 0.5 ), 0.0 );

    // The slope of the set, as if it were a hill, with the sun from the upper left.
    vec2 slope = vec2( z.x * grows.x + z.y * grows.y, z.y * grows.x - z.x * grows.y );
    float sun = dot( normalize( slope ), vec2( -0.6, 0.8 ) );

    float turn = sqrt( even ) * 1.15 + iTime * 0.05;
    vec3 color = 0.5 + 0.5 * cos( turn + vec3( 3.6, 2.9, 2.1 ) );
    color = mix( color, vec3( 1.0, 0.82, 0.5 ), 0.35 * smoothstep( 0.2, 1.0, sin( turn * 2.0 ) ) );
    return color * ( 0.72 + 0.34 * sun );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    // 14,000 times closer, and back.
    float zoom = exp( -4.9 * ( 1.0 - cos( iTime * 0.13 ) ) );
    vec2 middle = PLACE - iDrag * 3.0 * zoom;
    vec3 color = vec3( 0.0 );

    for ( int i = 0; i < 4; ++i ) {
        vec2 shift = vec2( mod( float( i ), 2.0 ), floor( float( i ) * 0.5 ) ) * 0.5 - 0.25;
        color += getColor( middle + 1.5 * zoom * ( 2.0 * ( fragCoord + shift ) - iResolution.xy ) / iResolution.y );
    }

    fragColor = vec4( pow( color * 0.25, vec3( 0.85 ) ), 1.0 );
}
