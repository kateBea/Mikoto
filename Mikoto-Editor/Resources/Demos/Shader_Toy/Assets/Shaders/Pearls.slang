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

// Balls between balls between balls: space is folded and turned inside out, again and again, and this is what is left.
// Drag to look around.

#include "ShaderToy.slang"

static const int STEPS = 150;
static const int FOLDS = 8;
static const float FAR = 24.0;

// x: how far. y and z: how close the folds came to some places, for the colors.
vec3 findAway( vec3 p ) {
    float size = 1.0;
    float middle = 10.0;
    float plane = 10.0;
    float inside = 1.16 + 0.06 * sin( iTime * 0.09 );

    for ( int i = 0; i < FOLDS; ++i ) {
        p = 2.0 * fract( 0.5 * p + 0.5 ) - 1.0;
        float square = dot( p, p );
        float grow = inside / max( square, 0.0001 );
        middle = min( middle, square );
        plane = min( plane, abs( p.y ) );
        p *= grow;
        size *= grow;
    }

    return vec3( 0.25 * abs( p.y ) / size, middle, plane );
}

vec3 getNormal( vec3 p, float way ) {
    vec2 e = vec2( 0.0006 * max( way, 0.4 ), 0.0 );
    return normalize( vec3(
        findAway( p + e.xyy ).x - findAway( p - e.xyy ).x,
        findAway( p + e.yxy ).x - findAway( p - e.yxy ).x,
        findAway( p + e.yyx ).x - findAway( p - e.yyx ).x ) );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    float time = iTime * 0.16;
    vec3 eye = vec3( 2.6 * cos( 0.33 * time ), 0.42 + 0.22 * sin( 0.7 * time ), 2.4 * sin( 0.27 * time ) );
    vec3 target = vec3( 2.6 * cos( 0.33 * time + 0.5 ), 0.30, 2.4 * sin( 0.27 * time + 0.5 ) );
    vec3 forward = normalize( target - eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );

    vec2 look = 3.0 * iDrag;
    vec3 direction = normalize( vec3( p, 1.4 ) );
    direction.yz = mat2( cos( look.y ), sin( look.y ), -sin( look.y ), cos( look.y ) ) * direction.yz;
    direction.xz = mat2( cos( look.x ), sin( look.x ), -sin( look.x ), cos( look.x ) ) * direction.xz;
    direction = direction.x * right + direction.y * cross( forward, right ) + direction.z * forward;

    float way = 0.01;
    float steps = 0.0;
    vec3 hit = vec3( 1.0 );

    for ( int i = 0; i < STEPS && way < FAR; ++i ) {
        hit = findAway( eye + direction * way );

        if ( hit.x < 0.0008 * way ) {
            break;
        }

        way += hit.x;
        steps += 1.0;
    }

    vec3 fog = mix( vec3( 0.015, 0.025, 0.05 ), vec3( 0.16, 0.08, 0.06 ), 0.5 - 0.5 * direction.y );
    vec3 color = fog;

    if ( way < FAR ) {
        vec3 at = eye + direction * way;
        vec3 normal = getNormal( at, way );
        vec3 sun = normalize( vec3( 0.5, 0.7, -0.4 ) );

        vec3 pearl = mix( vec3( 1.0, 0.62, 0.22 ), vec3( 0.62, 0.05, 0.10 ), smoothstep( 0.10, 0.75, hit.y ) );
        pearl = mix( pearl, vec3( 0.03, 0.26, 0.50 ), smoothstep( 0.22, 0.0, hit.z ) * 0.70 );
        pearl = mix( pearl, 0.5 + 0.5 * cos( 6.2831 * ( 1.1 * hit.y + vec3( 0.02, 0.16, 0.34 ) ) ), 0.42 );
        float open = pow( clamp( 1.0 - steps / float( STEPS ), 0.0, 1.0 ), 1.6 );
        float edge = pow( 1.0 - max( dot( normal, -direction ), 0.0 ), 4.0 );
        float shine = pow( max( dot( reflect( direction, normal ), sun ), 0.0 ), 30.0 );

        color = pearl * ( vec3( 1.5, 1.2, 0.95 ) * max( dot( normal, sun ), 0.0 ) + vec3( 0.28, 0.36, 0.52 ) * ( 0.6 + 0.4 * normal.y ) ) * open;
        color += ( 0.5 * shine + 0.35 * edge * vec3( 0.6, 0.75, 1.0 ) ) * open;
        color = mix( fog, color, exp( -0.11 * way ) );
    }

    fragColor = vec4( pow( color / ( 1.0 + 0.2 * color ), vec3( 0.5 ) ), 1.0 );
}
