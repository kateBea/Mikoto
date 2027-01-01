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

// Clouds of gas without a surface: the ray collects their light step by step. Hold the mouse to look around.

#include "ShaderToy.slang"

static const int STEPS = 48;
static const float STEP = 0.13;

float getChance( vec3 p ) {
    p = fract( p * 0.3183099 + vec3( 0.71, 0.113, 0.419 ) );
    p *= 17.0;
    return fract( p.x * p.y * p.z * ( p.x + p.y + p.z ) );
}

float getNoise( vec3 p ) {
    vec3 cell = floor( p );
    vec3 f = fract( p );
    f = f * f * ( 3.0 - 2.0 * f );
    vec2 e = vec2( 0.0, 1.0 );

    return mix( mix( mix( getChance( cell + e.xxx ), getChance( cell + e.yxx ), f.x ), mix( getChance( cell + e.xyx ), getChance( cell + e.yyx ), f.x ), f.y ),
        mix( mix( getChance( cell + e.xxy ), getChance( cell + e.yxy ), f.x ), mix( getChance( cell + e.xyy ), getChance( cell + e.yyy ), f.x ), f.y ), f.z );
}

float getClouds( vec3 p ) {
    float sum = 0.0;
    float size = 0.5;

    for ( int i = 0; i < 5; ++i ) {
        sum += size * getNoise( p );
        p = p * 2.03 + vec3( 1.7, 9.2, 3.1 );
        size *= 0.5;
    }

    return sum;
}

vec3 getStars( vec3 direction ) {
    vec3 color = vec3( 0.0 );

    for ( int i = 0; i < 3; ++i ) {
        vec3 p = direction * ( 60.0 + 50.0 * float( i ) );
        vec3 cell = floor( p );
        float chance = getChance( cell + 31.0 * float( i ) );
        float away = length( fract( p ) - 0.5 );
        float shine = smoothstep( 0.965, 1.0, chance ) * exp( -90.0 * away * away );
        color += mix( vec3( 1.0, 0.75, 0.55 ), vec3( 0.65, 0.8, 1.0 ), fract( chance * 77.0 ) ) * shine * ( 1.2 + 0.5 * sin( iTime * 2.0 + chance * 900.0 ) );
    }

    return color;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    vec2 look = iMouse.z > 0.0 ? 2.4 * ( iMouse.xy / iResolution.xy - 0.5 ) : vec2( 0.35 * sin( iTime * 0.05 ), 0.1 * sin( iTime * 0.08 ) );

    vec3 direction = normalize( vec3( p, 1.7 ) );
    direction.yz = mat2( cos( look.y ), sin( look.y ), -sin( look.y ), cos( look.y ) ) * direction.yz;
    direction.xz = mat2( cos( look.x ), sin( look.x ), -sin( look.x ), cos( look.x ) ) * direction.xz;
    vec3 eye = vec3( 0.3, 0.2, iTime * 0.12 );

    vec3 color = vec3( 0.0 );
    float left = 1.0; // of what lies behind

    // Each pixel starts a little elsewhere, so that the steps don't show.
    float way = 0.6 + STEP * fract( 52.9829189 * fract( dot( fragCoord, vec2( 0.06711056, 0.00583715 ) ) ) + 0.618 * float( iFrame % 64 ) );

    for ( int i = 0; i < STEPS && left > 0.02; ++i ) {
        vec3 at = eye + direction * way;
        float shape = getClouds( at * 1.15 );
        float thick = smoothstep( 0.53, 0.86, shape );

        if ( thick > 0.0 ) {
            float warm = getNoise( at * 0.55 + 4.0 );
            vec3 gas = mix( vec3( 0.10, 0.24, 0.85 ), vec3( 1.0, 0.24, 0.30 ), smoothstep( 0.3, 0.7, warm ) );
            gas = mix( gas, vec3( 1.0, 0.72, 0.38 ), smoothstep( 0.45, 0.95, thick ) );

            float kept = exp( -thick * 3.4 * STEP );
            color += left * gas * ( 1.0 - kept ) * ( 0.16 + 1.25 * thick );
            left *= kept;
        }

        way += STEP;
    }

    color += left * ( getStars( direction ) + vec3( 0.006, 0.007, 0.018 ) );
    fragColor = vec4( pow( 1.0 - exp( -1.9 * color ), vec3( 0.68 ) ), 1.0 );
}
