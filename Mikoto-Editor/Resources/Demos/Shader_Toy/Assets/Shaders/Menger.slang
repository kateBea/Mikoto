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

// A flight through Menger's sponge: a cube without its middle, made of cubes without their middles, and so on. Drag to look
// around.

#include "ShaderToy.slang"

static const int STEPS = 120;
static const int LEVELS = 5;
static const float FAR = 9.0;

// x: how far the sponge is. y: how deep the hole is that the nearest edge belongs to.
vec2 findAway( vec3 p ) {
    // Endless sponges, side by side.
    vec3 q = mod( p + 1.0, 2.0 ) - 1.0;
    float away = -1.0;
    float depth = 0.0;
    float scale = 1.0;

    for ( int i = 0; i < LEVELS; ++i ) {
        vec3 a = mod( q * scale, 2.0 ) - 1.0;
        scale *= 3.0;
        vec3 r = abs( 1.0 - 3.0 * abs( a ) );
        float hole = ( min( max( r.x, r.y ), min( max( r.y, r.z ), max( r.z, r.x ) ) ) - 1.0 ) / scale;

        if ( hole > away ) {
            away = hole;
            depth = float( i );
        }
    }

    return vec2( away, depth );
}

vec3 getNormal( vec3 p, float way ) {
    vec2 e = vec2( 0.0006 * max( way, 0.4 ), 0.0 );
    return normalize( vec3(
        findAway( p + e.xyy ).x - findAway( p - e.xyy ).x,
        findAway( p + e.yxy ).x - findAway( p - e.yxy ).x,
        findAway( p + e.yyx ).x - findAway( p - e.yyx ).x ) );
}

// Through the middle of the holes, around corners.
vec3 getPath( float time ) {
    return vec3( 0.16 * sin( time * 0.9 ), 0.14 * cos( time * 0.7 ), time * 0.55 );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    vec3 eye = getPath( iTime );
    vec3 forward = normalize( getPath( iTime + 0.6 ) - eye );

    vec2 look = vec2( 0.35 * sin( iTime * 0.23 ), 0.20 * sin( iTime * 0.31 ) ) + 3.0 * iDrag;
    vec3 direction = normalize( vec3( p, 1.25 ) );
    direction.yz = mat2( cos( look.y ), sin( look.y ), -sin( look.y ), cos( look.y ) ) * direction.yz;
    direction.xz = mat2( cos( look.x ), sin( look.x ), -sin( look.x ), cos( look.x ) ) * direction.xz;
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );
    direction = direction.x * right + direction.y * cross( forward, right ) + direction.z * forward;

    float way = 0.0;
    float steps = 0.0;
    vec2 hit = vec2( 1.0, 0.0 );

    for ( int i = 0; i < STEPS && way < FAR; ++i ) {
        hit = findAway( eye + direction * way );

        if ( hit.x < 0.0007 * way ) {
            break;
        }

        way += hit.x;
        steps += 1.0;
    }

    vec3 fog = mix( vec3( 0.95, 0.48, 0.20 ), vec3( 0.10, 0.14, 0.32 ), 0.5 + 0.5 * direction.y );
    vec3 color = fog;

    if ( way < FAR ) {
        vec3 at = eye + direction * way;
        vec3 normal = getNormal( at, way );
        vec3 stone = 0.5 + 0.5 * cos( hit.y * 0.95 + vec3( 0.2, 0.9, 1.9 ) );
        stone = mix( vec3( 0.62, 0.55, 0.50 ), stone, 0.62 );

        // A lamp that flies ahead, and light from the sky at both ends of the holes.
        vec3 lamp = getPath( iTime + 1.5 ) - at;
        float glow = max( dot( normal, normalize( lamp ) ), 0.0 ) / ( 0.25 + 1.6 * dot( lamp, lamp ) );
        float open = 1.0 / ( 1.0 + 0.028 * steps );
        vec3 sky = mix( vec3( 0.30, 0.16, 0.12 ), vec3( 0.26, 0.38, 0.62 ), 0.5 + 0.5 * normal.y );
        color = stone * ( vec3( 1.5, 1.0, 0.6 ) * glow + sky * open * ( 0.8 + 0.3 * normal.x ) );
        color = mix( fog, color, exp( -0.10 * way * way ) );
    }

    fragColor = vec4( pow( color / ( 1.0 + 0.25 * color ), vec3( 0.55 ) ), 1.0 );
}
