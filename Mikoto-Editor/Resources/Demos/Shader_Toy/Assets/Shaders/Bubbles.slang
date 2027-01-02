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

// Soap bubbles. Their skin is about as thin as a wave of light is long, so the waves from its two sides meet and make the
// colors. Drag to look around.

#include "ShaderToy.slang"

static const int BUBBLES = 15;
static const int SKINS = 14;

float getChance( float n ) {
    return fract( sin( n * 127.1 ) * 43758.5453 );
}

vec4 getBubble( int index ) {
    float n = float( index );
    float rise = fract( getChance( n ) + iTime * ( 0.012 + 0.012 * getChance( n + 3.0 ) ) );
    float angle = 6.2831 * getChance( n + 7.0 ) + 0.07 * iTime;
    float radius = 0.5 + 2.3 * getChance( n + 11.0 );
    float size = 0.16 + 0.55 * pow( getChance( n + 13.0 ), 2.0 );
    vec3 middle = vec3( cos( angle ) * radius, -2.6 + 5.2 * rise, sin( angle ) * radius );
    return vec4( middle + 0.12 * sin( iTime * vec3( 0.5, 0.7, 0.6 ) + n ), index == 0 ? 0.95 : size );
}

// An evening in a garden: a low sun, a hedge, and lamps in it.
vec3 getGarden( vec3 way ) {
    vec3 color = mix( vec3( 0.60, 0.28, 0.20 ), vec3( 0.045, 0.070, 0.17 ), smoothstep( -0.02, 0.55, way.y ) );
    color += vec3( 1.0, 0.45, 0.18 ) * 0.55 * pow( max( dot( way, normalize( vec3( 0.75, 0.10, 0.65 ) ) ), 0.0 ), 10.0 );
    float angle = atan( way.z, way.x );
    float hedge = 0.02 + 0.05 * sin( angle * 5.0 ) + 0.03 * sin( angle * 13.0 + 1.0 ) + 0.02 * sin( angle * 29.0 );
    color = mix( color, vec3( 0.018, 0.030, 0.026 ), smoothstep( 0.05, -0.03, way.y - hedge ) );

    for ( int i = 0; i < 22; ++i ) {
        float n = float( i );
        float at = 6.2831 * getChance( n + 50.0 );
        vec3 lamp = normalize( vec3( cos( at ), -0.10 + 0.20 * getChance( n + 30.0 ), sin( at ) ) );
        color += vec3( 1.0, 0.55, 0.20 ) * 1.5 * smoothstep( 0.9994, 0.9997, dot( way, lamp ) );
    }

    // A tall window, as it shows in every bubble.
    vec2 pane = vec2( way.x, way.y - 0.55 ) / max( -way.z, 0.05 );
    vec2 edge = abs( abs( pane ) - vec2( 0.21, 0.24 ) );
    color += vec3( 0.85, 0.92, 1.0 ) * 2.4 * step( 0.05, -way.z ) * smoothstep( 0.19, 0.17, edge.x ) * smoothstep( 0.22, 0.20, edge.y );
    return color;
}

// What a skin of this thickness, in nanometers, throws back of red, green and blue.
vec3 getFilm( float thick, float facing ) {
    float inside = sqrt( 1.0 - ( 1.0 - facing * facing ) / ( 1.33 * 1.33 ) );
    vec3 turn = 2.0 * 3.1416 * 1.33 * thick * inside / vec3( 625.0, 535.0, 450.0 );
    float a = ( facing - 1.33 * inside ) / ( facing + 1.33 * inside );
    float b = ( inside - 1.33 * facing ) / ( inside + 1.33 * facing );
    float once = clamp( 0.5 * ( a * a + b * b ), 0.0, 0.98 );
    vec3 wave = 4.0 * once * sin( turn ) * sin( turn );
    return wave / ( ( 1.0 - once ) * ( 1.0 - once ) + wave );
}

float getThickness( vec3 normal, float n ) {
    // The water runs down, so the skin is thin on top, and it swirls.
    vec3 q = normal * 2.2 + n * 7.0;
    float time = iTime * 0.22;

    for ( int i = 0; i < 4; ++i ) {
        q += 0.55 * sin( q.yzx * 1.7 + time + float( i ) );
    }

    return 430.0 - 250.0 * normal.y + 150.0 * sin( q.x ) * sin( q.y + 1.0 );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    float angle = 0.35 + 0.03 * iTime + 4.0 * iDrag.x;
    float height = clamp( 0.05 + 1.2 * iDrag.y, -1.2, 1.2 );
    vec3 eye = 5.6 * vec3( sin( angle ) * cos( height ), sin( height ), -cos( angle ) * cos( height ) );
    vec3 forward = normalize( -eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );
    vec3 way = normalize( p.x * right + p.y * cross( forward, right ) + 2.1 * forward );

    vec3 color = vec3( 0.0 );
    vec3 share = vec3( 1.0 );
    float walked = 0.0;

    // From skin to skin, the near ones first. Light goes straight through a bubble, so the way never bends.
    for ( int i = 0; i < SKINS; ++i ) {
        float away = 1e4;
        vec3 normal = vec3( 0.0 );
        float which = 0.0;

        for ( int k = 0; k < BUBBLES; ++k ) {
            vec4 bubble = getBubble( k );
            vec3 off = eye - bubble.xyz;
            float half = dot( off, way );
            float inside = half * half - dot( off, off ) + bubble.w * bubble.w;

            if ( inside <= 0.0 ) {
                continue;
            }

            inside = sqrt( inside );
            float near = -half - inside > walked ? -half - inside : -half + inside;

            if ( near > walked && near < away ) {
                away = near;
                normal = ( eye + way * near - bubble.xyz ) / bubble.w;
                which = float( k );
            }
        }

        if ( away > 1e3 ) {
            break;
        }

        vec3 toward = dot( normal, way ) < 0.0 ? normal : -normal;
        vec3 film = getFilm( getThickness( normal, which ), max( -dot( toward, way ), 0.02 ) );
        color += share * min( film * 1.5, vec3( 1.0 ) ) * ( getGarden( reflect( way, toward ) ) + 0.02 );
        share *= 1.0 - film;
        walked = away + 0.001;
    }

    color += share * getGarden( way );
    color = color * ( 2.51 * color + 0.03 ) / ( color * ( 2.43 * color + 0.59 ) + 0.14 );
    fragColor = vec4( pow( clamp( color, 0.0, 1.0 ), vec3( 0.4545 ) ), 1.0 );
}
