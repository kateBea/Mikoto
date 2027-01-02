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

// A tree that is its own branches: a trunk, and at its end the same tree twice, smaller and turned. The wind turns it more.

#include "ShaderToy.slang"

static const int LEVELS = 12;

float getChance( float n ) {
    return fract( sin( n * 127.1 ) * 43758.5453 );
}

// How far a rounded stick is, from ( 0, 0 ) up to its height.
float getStick( vec2 p, float height, float thick ) {
    p.y -= clamp( p.y, 0.0, height );
    return length( p ) - thick;
}

vec2 turn( vec2 p, float angle ) {
    return mat2( cos( angle ), -sin( angle ), sin( angle ), cos( angle ) ) * p;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    float ground = -0.78 + 0.03 * sin( p.x * 1.6 + 0.4 );

    // An evening, with the sun behind the tree.
    vec2 sun = vec2( 0.34, -0.12 );
    vec3 color = mix( vec3( 1.0, 0.56, 0.28 ), vec3( 0.16, 0.20, 0.42 ), smoothstep( -0.7, 1.0, p.y ) );
    color += vec3( 1.0, 0.62, 0.30 ) * 0.55 * exp( -2.0 * length( p - sun ) );
    color = mix( color, vec3( 1.0, 0.93, 0.74 ), smoothstep( 0.205, 0.195, length( p - sun ) ) );

    float wind = 0.05 * sin( iTime * 0.9 ) + 0.035 * sin( iTime * 2.3 + p.y * 2.0 );
    float spread = 0.46 + 0.05 * sin( iTime * 0.21 ) + 0.5 * iDrag.x;

    vec2 q = p - vec2( -0.05, ground );
    float scale = 1.0;
    float height = 0.42;
    float wood = 10.0;
    float leaves = 10.0;
    float which = 1.0;

    for ( int i = 0; i < LEVELS; ++i ) {
        float n = float( i );
        wood = min( wood, getStick( q, height, 0.034 * ( 1.0 - 0.3 * clamp( q.y / height, 0.0, 1.0 ) ) ) / scale );

        // To the end of this branch, then into the half that the pixel is in.
        q.y -= height;
        float side = q.x < 0.0 ? -1.0 : 1.0;
        which = which * 2.0 + ( side > 0.0 ? 1.0 : 0.0 );
        float angle = side * spread * ( 1.0 + 0.35 * ( getChance( mod( which, 61.0 ) ) - 0.5 ) ) + wind * ( 0.3 + 0.12 * n );
        q = turn( q, -angle );

        float shrink = 1.0 / ( 0.74 + 0.05 * getChance( mod( which, 37.0 ) + 3.0 ) );
        q *= shrink;
        scale *= shrink;

        if ( i > 4 ) {
            leaves = min( leaves, ( length( q - vec2( 0.0, 0.22 ) ) - 0.25 ) / scale );
        }
    }

    float soft = 1.5 / iResolution.y;
    vec3 leaf = mix( vec3( 0.55, 0.16, 0.08 ), vec3( 0.95, 0.52, 0.16 ), getChance( mod( which, 97.0 ) ) );
    leaf += vec3( 0.7, 0.35, 0.1 ) * exp( -3.0 * length( p - sun ) );
    color = mix( color, vec3( 0.09, 0.045, 0.05 ), smoothstep( soft, -soft, wood ) );
    color = mix( color, leaf, 0.82 * smoothstep( soft, -soft, leaves ) );

    // The hill, and leaves that fall.
    color = mix( color, vec3( 0.07, 0.045, 0.06 ), smoothstep( 0.006, -0.006, p.y - ground ) );

    for ( int i = 0; i < 14; ++i ) {
        float n = float( i );
        float falls = fract( iTime * ( 0.045 + 0.03 * getChance( n ) ) + getChance( n + 20.0 ) );
        vec2 at = vec2( -0.75 + 1.5 * getChance( n + 40.0 ) + 0.10 * sin( falls * 22.0 + n ) + 0.35 * falls, 0.55 - 1.38 * falls );
        vec2 away = turn( p - at, falls * 14.0 + n ) * vec2( 1.0, 2.2 );
        color = mix( color, vec3( 0.80, 0.34, 0.10 ), smoothstep( 0.014, 0.009, length( away ) ) );
    }

    fragColor = vec4( color, 1.0 );
}
