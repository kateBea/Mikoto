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

// A window of stained glass: each piece belongs to the nearest of many points, and lead runs where two are equally near.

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

vec2 getPoint( vec2 cell ) {
    vec2 chance = vec2( getChance( cell ), getChance( cell + 57.3 ) );
    return 0.5 + 0.38 * sin( 6.2831 * chance + iTime * 0.35 );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    vec2 q = p * 2.6 + vec2( 10.0 );
    vec2 cell = floor( q );
    vec2 f = fract( q );

    // The nearest point, and then how far the border to its neighbors is.
    vec2 nearest = vec2( 0.0 );
    vec2 nearestAway = vec2( 8.0 );

    for ( int y = -1; y <= 1; ++y ) {
        for ( int x = -1; x <= 1; ++x ) {
            vec2 next = vec2( float( x ), float( y ) );
            vec2 away = next + getPoint( cell + next ) - f;

            if ( dot( away, away ) < dot( nearestAway, nearestAway ) ) {
                nearestAway = away;
                nearest = next;
            }
        }
    }

    float border = 8.0;

    for ( int y = -2; y <= 2; ++y ) {
        for ( int x = -2; x <= 2; ++x ) {
            vec2 next = nearest + vec2( float( x ), float( y ) );
            vec2 away = next + getPoint( cell + next ) - f;
            vec2 between = away - nearestAway;

            if ( dot( between, between ) > 0.0001 ) {
                border = min( border, dot( 0.5 * ( nearestAway + away ), normalize( between ) ) );
            }
        }
    }

    // The sun behind the window, where the mouse is or by itself.
    vec2 sun = iMouse.z > 0.0 ? ( 2.0 * iMouse.xy - iResolution.xy ) / iResolution.y : vec2( 0.9 * sin( iTime * 0.21 ), 0.35 + 0.3 * sin( iTime * 0.33 ) );
    float light = 0.42 + 1.35 * exp( -1.1 * length( p - sun ) );

    float chance = getChance( cell + nearest + 7.0 );
    vec3 tint = 0.5 + 0.5 * cos( 6.2831 * ( chance + vec3( 0.0, 0.36, 0.68 ) ) );
    tint = mix( tint * tint * 1.15, vec3( 1.0, 0.72, 0.22 ), step( 0.86, chance ) );

    // Glass blown by mouth has streaks and bubbles.
    float streaks = getLayers( q * vec2( 2.2, 7.0 ) + chance * 40.0 );
    vec3 color = tint * light * ( 0.65 + 0.7 * streaks );
    color += vec3( 1.0, 0.9, 0.7 ) * 0.35 * pow( light, 3.0 ) * streaks;
    color *= 0.55 + 0.45 * smoothstep( 0.03, 0.22, border );

    // Lead, which is round and catches a little light.
    float lead = smoothstep( 0.055, 0.040, border );
    vec3 metal = vec3( 0.055, 0.058, 0.066 ) + 0.12 * smoothstep( 0.02, 0.0, abs( border - 0.022 ) ) * light;
    fragColor = vec4( pow( mix( color, metal, lead ), vec3( 0.7 ) ), 1.0 );
}
