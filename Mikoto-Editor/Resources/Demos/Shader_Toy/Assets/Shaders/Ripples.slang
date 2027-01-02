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

// A pond, with pebbles at its bottom. RipplesBuffer.slang moves the water. Hold the mouse to put a finger in.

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


float getWater( vec2 uv ) {
    return texture( iChannel0, uv ).x;
}

// The pebbles: each one fills most of its cell.
vec3 getGround( vec2 p ) {
    vec3 color = vec3( 0.0 );
    float top = -1.0;

    for ( int i = 0; i < 2; ++i ) {
        vec2 q = p * ( 4.5 + 2.6 * float( 1 - i ) ) + 17.0 * float( i );
        vec2 cell = floor( q );

        for ( int y = -1; y <= 1; ++y ) {
            for ( int x = -1; x <= 1; ++x ) {
                vec2 next = cell + vec2( float( x ), float( y ) );
                float chance = getChance( next );
                vec2 away = q - next - 0.5 - 0.28 * vec2( sin( chance * 50.0 ), cos( chance * 77.0 ) );
                float turn = chance * 6.28;
                away = mat2( cos( turn ), sin( turn ), -sin( turn ), cos( turn ) ) * away * vec2( 1.0, 1.25 + 0.5 * chance );
                float height = 1.0 - dot( away, away ) / ( 0.20 + 0.10 * chance ) + 0.25 * float( i ) + 0.2 * chance;

                if ( height > max( top, 0.25 * float( i ) + 0.2 * chance ) ) {
                    top = height;
                    vec3 stone = mix( vec3( 0.34, 0.30, 0.26 ), vec3( 0.52, 0.47, 0.42 ), fract( chance * 7.0 ) );
                    stone = mix( stone, vec3( 0.22, 0.28, 0.30 ), step( 0.7, fract( chance * 19.0 ) ) );
                    stone = mix( stone, vec3( 0.55, 0.34, 0.24 ), step( 0.86, fract( chance * 31.0 ) ) );
                    float round_ = clamp( height - 0.25 * float( i ) - 0.2 * chance, 0.0, 1.0 );
                    color = stone * ( 0.30 + 0.85 * sqrt( round_ ) ) * ( 0.8 + 0.4 * getLayers( q * 5.0 ) );
                }
            }
        }
    }

    return top < 0.0 ? vec3( 0.07, 0.065, 0.055 ) : color;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 uv = fragCoord / iResolution.xy;
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    vec2 e = 1.5 / vec2( textureSize( iChannel0, 0 ) );

    vec2 slope = vec2( getWater( uv + vec2( e.x, 0.0 ) ) - getWater( uv - vec2( e.x, 0.0 ) ), getWater( uv + vec2( 0.0, e.y ) ) - getWater( uv - vec2( 0.0, e.y ) ) );
    vec3 normal = normalize( vec3( -slope * 2.6, 1.0 ) );

    // The water bends what is below it, and gathers the light where it bulges.
    vec3 color = getGround( p + normal.xy * 0.22 );
    float bulge = 4.0 * getWater( uv ) - getWater( uv + 2.0 * vec2( e.x, 0.0 ) ) - getWater( uv - 2.0 * vec2( e.x, 0.0 ) ) - getWater( uv + 2.0 * vec2( 0.0, e.y ) ) - getWater( uv - 2.0 * vec2( 0.0, e.y ) );
    color *= 1.0 + clamp( bulge * 4.5, -0.45, 1.6 );
    color *= 1.25 * vec3( 0.66, 0.95, 0.90 );
    color += vec3( 0.010, 0.050, 0.060 );

    // The sky, and the sun in it.
    vec3 back = reflect( normalize( vec3( p * 0.25, -1.0 ) ), normal );
    float mirror = 0.04 + 0.55 * pow( 1.0 - clamp( back.z, 0.0, 1.0 ), 1.5 );
    color = mix( color, vec3( 0.55, 0.75, 0.95 ), mirror );
    color += vec3( 1.0, 0.95, 0.8 ) * 0.9 * pow( max( dot( back, normalize( vec3( -0.38, 0.42, 1.0 ) ) ), 0.0 ), 180.0 );
    fragColor = vec4( pow( color, vec3( 0.86 ) ), 1.0 );
}
