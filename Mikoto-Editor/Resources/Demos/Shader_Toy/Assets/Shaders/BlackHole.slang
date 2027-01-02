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

// A black hole bends the light that passes it, so the disk behind it shows above and below. Drag to go around it.

#include "ShaderToy.slang"

static const int STEPS = 220;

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


vec3 getStars( vec3 direction ) {
    vec3 color = vec3( 0.0 );

    for ( int i = 0; i < 2; ++i ) {
        vec2 at = vec2( atan( direction.z, direction.x ), asin( clamp( direction.y, -1.0, 1.0 ) ) ) * ( 26.0 + 22.0 * float( i ) );
        vec2 cell = floor( at );
        float chance = getChance( cell + 50.0 * float( i ) );
        vec2 away = fract( at ) - 0.5 - 0.3 * vec2( sin( chance * 90.0 ), cos( chance * 70.0 ) );
        color += step( 0.86, chance ) * mix( vec3( 1.0, 0.75, 0.5 ), vec3( 0.6, 0.75, 1.0 ), fract( chance * 33.0 ) ) * exp( -90.0 * dot( away, away ) );
    }

    float band = exp( -9.0 * pow( direction.y + 0.35 * direction.x, 2.0 ) );
    return color + vec3( 0.14, 0.10, 0.20 ) * band * getLayers( direction.xz * 4.0 + direction.y * 3.0 );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    float angle = 6.2831 * iDrag.x + 0.06 * iTime;
    float height = 0.16 + 1.5 * iDrag.y;
    vec3 eye = 15.0 * vec3( cos( angle ) * cos( height ), sin( height ), sin( angle ) * cos( height ) );

    vec3 forward = normalize( -eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );
    vec3 up = cross( forward, right );
    vec2 tilted = mat2( 0.985, 0.174, -0.174, 0.985 ) * p;

    vec3 at = eye;
    vec3 way = normalize( tilted.x * right + tilted.y * up + 1.75 * forward );
    vec3 turn = cross( at, way );
    float bend = 1.5 * dot( turn, turn );

    vec3 color = vec3( 0.0 );
    float left = 1.0;
    float glow = 0.0;
    bool fell = false;

    for ( int i = 0; i < STEPS; ++i ) {
        float away = length( at );

        if ( away < 1.0 ) {
            fell = true;
            break;
        }

        if ( away > 22.0 || left < 0.01 ) {
            break;
        }

        // The size of a step fits how much the way bends here.
        float stride = clamp( 0.10 * away - 0.05, 0.03, 0.8 );
        way -= at * bend / pow( away, 5.0 ) * stride;
        vec3 next = at + way * stride;
        glow += stride * 0.010 / ( 0.15 + ( away - 1.5 ) * ( away - 1.5 ) );

        // Through the plane of the disk.
        if ( at.y * next.y < 0.0 ) {
            vec3 hit = mix( at, next, at.y / ( at.y - next.y ) );
            float radius = length( hit.xz );

            if ( radius > 2.5 && radius < 9.0 ) {
                // What is closer goes around faster, which pulls everything into streaks.
                float turned = atan( hit.z, hit.x ) + iTime * 3.2 / pow( radius, 1.5 );
                float streaks = getLayers( vec2( radius * 3.4, 1.5 * sin( turned ) ) ) * 0.6 + getLayers( vec2( radius * 7.0, 3.0 * cos( turned ) + 7.0 ) ) * 0.6;
                float edge = smoothstep( 2.5, 3.1, radius ) * smoothstep( 9.0, 4.5, radius );
                float thick = clamp( edge * ( 0.15 + 1.5 * streaks * streaks ), 0.0, 1.0 );

                // The side that comes toward us is brighter and bluer.
                vec3 flow = normalize( vec3( hit.z, 0.0, -hit.x ) );
                float toward = 1.0 + 0.62 * dot( flow, normalize( way ) ) / sqrt( radius * 0.45 );
                float heat = 2.9 / radius;
                vec3 tint = mix( vec3( 1.0, 0.30, 0.07 ), vec3( 1.0, 0.86, 0.66 ), clamp( heat * toward * 1.15 - 0.25, 0.0, 1.0 ) );

                color += left * thick * tint * 3.0 * heat * heat * pow( toward, 3.0 );
                left *= 1.0 - 0.85 * thick;
            }
        }

        at = next;
    }

    if ( fell ) {
        left *= 0.15;
    }
    else {
        color += left * getStars( normalize( way ) );
    }

    color += vec3( 1.0, 0.55, 0.25 ) * glow * left;
    fragColor = vec4( pow( 1.0 - exp( -1.35 * color ), vec3( 0.6 ) ), 1.0 );
}
