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

// A lava lamp: every blob pulls at the color around it, and where enough of them pull, there is wax.

#include "ShaderToy.slang"

static const int BLOBS = 7;

// How strongly the blobs pull here, and in z how hot they are.
vec3 getPull( vec2 p ) {
    vec3 pull = vec3( 0.0 );

    for ( int i = 0; i < BLOBS; ++i ) {
        float n = float( i );
        float speed = 0.16 + 0.05 * fract( n * 0.618 );
        float size = 0.10 + 0.09 * fract( n * 0.381 + 0.2 );
        vec2 middle = vec2( 0.34 * sin( n * 2.4 + iTime * speed * 0.7 ), 1.05 * sin( n * 1.7 + iTime * speed * 1.9 ) );
        vec2 away = p - middle;
        float share = size * size / ( dot( away, away ) + 0.002 );
        pull += vec3( share, 0.0, share * ( 0.5 - 0.45 * middle.y ) );
    }

    // The mouse is a blob as well.
    if ( iMouse.z > 0.0 ) {
        vec2 away = p - ( 2.0 * iMouse.xy - iResolution.xy ) / iResolution.y;
        float share = 0.035 / ( dot( away, away ) + 0.002 );
        pull += vec3( share, 0.0, share );
    }

    // And wax lies at the bottom and the top.
    float pools = 0.05 / ( abs( p.y + 1.12 ) + 0.05 ) + 0.03 / ( abs( p.y - 1.12 ) + 0.05 );
    return pull + vec3( pools, 0.0, pools * ( p.y < 0.0 ? 1.0 : 0.1 ) );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;

    // The glass is narrower at the top.
    float wide = 0.66 - 0.16 * p.y - 0.08 * p.y * p.y;
    float across = p.x / wide;

    vec3 pull = getPull( p );
    vec2 e = vec2( 0.006, 0.0 );
    vec2 slope = vec2( getPull( p + e.xy ).x - getPull( p - e.xy ).x, getPull( p + e.yx ).x - getPull( p - e.yx ).x ) / ( 2.0 * e.x );
    float warm = clamp( pull.z / max( pull.x, 0.01 ), 0.0, 1.0 );

    vec3 liquid = mix( vec3( 0.16, 0.02, 0.24 ), vec3( 0.55, 0.06, 0.26 ), 0.5 - 0.45 * p.y );
    vec3 wax = mix( vec3( 0.95, 0.16, 0.22 ), vec3( 1.0, 0.62, 0.16 ), warm );

    // Round at its edges, and lit from below.
    float deep = max( pull.x, 0.3 );
    vec3 normal = normalize( vec3( -slope / ( deep * deep * deep ), 1.6 ) );
    wax *= 0.62 + 0.45 * max( -normal.y, 0.0 ) + 0.28 * normal.z;
    wax += vec3( 1.0, 0.8, 0.6 ) * 0.5 * pow( max( dot( normal, normalize( vec3( -0.5, 0.55, 0.7 ) ) ), 0.0 ), 24.0 );

    vec3 color = mix( liquid + vec3( 0.5, 0.12, 0.08 ) * 0.5 * smoothstep( 0.4, 1.0, pull.x ), wax, smoothstep( 0.97, 1.03, pull.x ) );
    color *= 1.0 - 0.55 * pow( abs( across ), 5.0 );
    color += vec3( 1.0, 0.85, 0.9 ) * 0.16 * smoothstep( 0.05, 0.0, abs( across + 0.78 ) ) * smoothstep( 1.0, 0.3, abs( p.y ) );

    // The room around the lamp.
    vec3 room = vec3( 0.05, 0.03, 0.07 ) + vec3( 0.55, 0.14, 0.20 ) * 0.28 * exp( -2.2 * ( abs( p.x ) - wide ) );
    color = mix( room, color, smoothstep( 0.008, -0.008, abs( p.x ) - wide ) );
    fragColor = vec4( color, 1.0 );
}
