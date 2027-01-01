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

// A plane that is folded onto itself again and again. Hold the mouse to fold it in another way.

#include "ShaderToy.slang"

static const float PI = 3.14159265;
static const int FOLDS = 5;

vec3 getPalette( float t ) {
    return 0.5 + 0.5 * cos( 2.0 * PI * ( vec3( 1.0, 0.9, 0.8 ) * t + vec3( 0.0, 0.18, 0.42 ) ) );
}

mat2 getTurn( float angle ) {
    return mat2( cos( angle ), sin( angle ), -sin( angle ), cos( angle ) );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = 1.25 * ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    vec2 hand = iMouse.z > 0.0 ? iMouse.xy / iResolution.xy : vec2( 0.5 + 0.2 * sin( iTime * 0.11 ), 0.5 + 0.2 * cos( iTime * 0.07 ) );

    // Six mirrors around the middle.
    float angle = atan( p.y, p.x ) + iTime * 0.05;
    angle = abs( mod( angle, PI / 3.0 ) - PI / 6.0 );
    vec2 q = length( p ) * vec2( cos( angle ), sin( angle ) );

    vec3 color = vec3( 0.0 );
    float scale = 1.0;
    mat2 turn = getTurn( 0.9 + 1.6 * ( hand.x - 0.5 ) + 0.1 * sin( iTime * 0.23 ) );

    for ( int i = 0; i < FOLDS; ++i ) {
        q = abs( q ) - vec2( 0.42, 0.25 + 0.25 * hand.y );
        q = turn * q * 1.42;
        scale *= 1.42;

        // How far the nearest line is, in the picture's own measure.
        float line = min( abs( q.x ), abs( length( q ) - 0.5 ) ) / scale;
        float light = 0.0045 / ( line + 0.0022 );
        vec3 tint = getPalette( float( i ) * 0.17 + length( p ) * 0.45 - iTime * 0.08 );
        color += tint * tint * light * 0.55;
    }

    color *= 1.15 - 0.3 * length( p );
    fragColor = vec4( pow( 1.0 - exp( -max( color, 0.0 ) ), vec3( 0.75 ) ), 1.0 );
}
