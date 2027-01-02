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

// Northern lights over a lake: curtains that hang in the sky, and the water below repeats them.

#include "ShaderToy.slang"

float getChance( vec2 cell ) {
    return fract( sin( dot( cell, vec2( 127.1, 311.7 ) ) ) * 43758.5453 );
}

float getNoise( vec2 p ) {
    vec2 cell = floor( p );
    vec2 f = fract( p );
    f = f * f * ( 3.0 - 2.0 * f );
    return mix( mix( getChance( cell ), getChance( cell + vec2( 1.0, 0.0 ) ), f.x ), mix( getChance( cell + vec2( 0.0, 1.0 ) ), getChance( cell + vec2( 1.0, 1.0 ) ), f.x ), f.y );
}

float getLayers( vec2 p ) {
    float sum = 0.0;
    float share = 0.5;

    for ( int i = 0; i < 5; ++i ) {
        sum += share * getNoise( p );
        p = mat2( 1.6, 1.2, -1.2, 1.6 ) * p + 3.7;
        share *= 0.5;
    }

    return sum;
}

// The curtains, looked at from below: each step is one sheet of them, higher up.
vec3 getCurtains( vec3 direction ) {
    vec3 sum = vec3( 0.0 );

    for ( int i = 0; i < 44; ++i ) {
        float height = 0.8 + 0.045 * float( i );
        vec2 at = direction.xz / max( direction.y + 0.12, 0.05 ) * height;
        float fold = getNoise( at * 0.9 + vec2( iTime * 0.05, 0.0 ) ) * 2.4;
        float line = abs( sin( at.x * 1.1 + fold + 0.6 * sin( at.y * 0.8 + iTime * 0.11 ) ) );
        float rays = 0.45 + 0.9 * getNoise( vec2( at.x * 9.0 + fold * 5.0, iTime * 0.35 ) );
        float share = exp( -14.0 * line ) * rays * exp( -0.055 * float( i ) ) * smoothstep( 0.0, 5.0, float( i ) );
        sum += share * mix( vec3( 0.10, 1.0, 0.45 ), vec3( 0.55, 0.15, 1.0 ), float( i ) / 44.0 );
    }

    return sum * 0.30 * smoothstep( 0.02, 0.28, direction.y );
}

vec3 getSky( vec3 direction ) {
    vec3 color = mix( vec3( 0.030, 0.055, 0.095 ), vec3( 0.006, 0.010, 0.030 ), smoothstep( 0.0, 0.5, direction.y ) );

    // Stars: one in some of the cells.
    vec2 place = direction.xy / ( abs( direction.z ) + 0.3 ) * 70.0;
    vec2 cell = floor( place );
    float chance = getChance( cell );
    vec2 away = fract( place ) - 0.2 - 0.6 * vec2( getChance( cell + 5.0 ), getChance( cell + 9.0 ) );
    float twinkle = 0.65 + 0.35 * sin( iTime * 2.0 + chance * 90.0 );
    color += vec3( 0.85, 0.92, 1.0 ) * step( 0.90, chance ) * twinkle * exp( -60.0 * dot( away, away ) ) * 0.9;

    return color + getCurtains( direction );
}

float getMountain( float x, float seed ) {
    return 0.10 * getLayers( vec2( x * 2.2 + seed, seed ) ) + 0.05 * getLayers( vec2( x * 9.0, seed * 2.0 ) );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    p.y += 0.45;

    // Below the shore it is the same picture upside down, shaken by waves.
    float water = step( p.y, 0.0 );
    vec2 seen = vec2( p.x, abs( p.y ) );
    float waves = getNoise( vec2( p.x * 7.0, 26.0 * log( abs( p.y ) + 0.05 ) + iTime * 0.9 ) ) - 0.5;
    seen += water * vec2( 0.35, 0.55 ) * waves * abs( p.y ) * 0.55;

    float side = seen.x + 2.5 * iDrag.x;
    vec3 direction = normalize( vec3( side, seen.y, 1.35 ) );
    vec3 color = getSky( direction );

    float far = getMountain( side, 3.0 ) + 0.06;
    float near = getMountain( side * 1.3, 11.0 ) - 0.012;
    color = mix( color, vec3( 0.030, 0.050, 0.075 ), smoothstep( 0.004, -0.004, seen.y - far ) );
    color = mix( color, vec3( 0.008, 0.013, 0.020 ), smoothstep( 0.004, -0.004, seen.y - near ) );

    color *= 1.0 - 0.42 * water;
    color += water * vec3( 0.004, 0.012, 0.018 );
    fragColor = vec4( pow( 1.0 - exp( -2.1 * color ), vec3( 0.62 ) ), 1.0 );
}
