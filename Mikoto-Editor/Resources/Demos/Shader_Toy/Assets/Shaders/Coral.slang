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

// A Julia set of four dimensions, cut open so that three are left. It changes its shape all the time. Drag to look around.

#include "ShaderToy.slang"

static const int STEPS = 110;
static const int JUMPS = 11;

vec4 square( vec4 q ) {
    return vec4( q.x * q.x - dot( q.yzw, q.yzw ), 2.0 * q.x * q.yzw );
}

vec4 getRule() {
    return 0.45 * cos( vec4( 0.5, 3.9, 1.4, 1.1 ) + iTime * 0.16 * vec4( 1.2, 1.7, 1.3, 2.5 ) ) - vec4( 0.3, 0.0, 0.0, 0.0 );
}

// x: how far. y: how close the jumps came to the middle.
vec2 findAway( vec3 p ) {
    vec4 rule = getRule();
    vec4 z = vec4( p, 0.0 );
    float grows = 1.0;
    float size = dot( z, z );
    float near = size;

    for ( int i = 0; i < JUMPS; ++i ) {
        grows *= 4.0 * size;
        z = square( z ) + rule;
        size = dot( z, z );
        near = min( near, size );

        if ( size > 8.0 ) {
            break;
        }
    }

    return vec2( 0.25 * log( max( size, 1e-9 ) ) * sqrt( size / max( grows, 1e-12 ) ), near );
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
    vec2 drag = vec2( 0.15, 0.62 ) + iDrag;
    float angle = 6.2831 * drag.x + 0.15 * iTime;
    float height = 1.3 * ( 2.0 * clamp( drag.y, 0.0, 1.0 ) - 1.0 );
    vec3 eye = 2.7 * vec3( cos( angle ) * cos( height ), sin( height ), sin( angle ) * cos( height ) );

    vec3 forward = normalize( -eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );
    vec3 up = cross( forward, right );
    vec3 direction = normalize( p.x * right + p.y * up + 2.1 * forward );

    vec3 color = mix( vec3( 0.02, 0.09, 0.14 ), vec3( 0.10, 0.36, 0.42 ), 0.5 + 0.5 * p.y - 0.25 * length( p ) );

    // Only where the ball around it is.
    float half = dot( eye, direction );
    float inside = half * half - dot( eye, eye ) + 1.7;
    float glow = 0.0;

    if ( inside > 0.0 ) {
        float way = -half - sqrt( inside );
        float end = -half + sqrt( inside );
        vec2 hit = vec2( 1.0 );

        for ( int i = 0; i < STEPS && way < end; ++i ) {
            hit = findAway( eye + direction * way );
            glow += exp( -26.0 * max( hit.x, 0.0 ) ) / float( STEPS );

            if ( hit.x < 0.0006 ) {
                break;
            }

            way += hit.x * 0.9;
        }

        if ( way < end ) {
            vec3 at = eye + direction * way;
            vec3 normal = getNormal( at, 0.5 );
            vec3 sun = normalize( vec3( 0.45, 0.8, -0.3 ) );
            float lit = max( dot( normal, sun ), 0.0 );

            // Two more looks toward the sun, for its shadow.
            lit *= smoothstep( 0.0, 0.05, findAway( at + normal * 0.01 + sun * 0.08 ).x ) * smoothstep( 0.0, 0.12, findAway( at + normal * 0.01 + sun * 0.28 ).x );

            float open = clamp( 0.35 + 5.0 * findAway( at + normal * 0.12 ).x, 0.0, 1.0 );
            float edge = pow( 1.0 - max( dot( normal, -direction ), 0.0 ), 3.0 );
            vec3 skin = mix( vec3( 0.90, 0.07, 0.12 ), vec3( 1.0, 0.36, 0.08 ), smoothstep( 0.35, 1.0, sqrt( hit.y ) ) );

            color = skin * ( vec3( 1.5, 1.35, 1.1 ) * lit + vec3( 0.26, 0.36, 0.42 ) * ( 0.65 + 0.35 * normal.y ) * open );
            color += vec3( 0.35, 0.8, 0.9 ) * 0.45 * edge * open;
            color += 0.5 * pow( max( dot( reflect( direction, normal ), sun ), 0.0 ), 40.0 ) * lit;
        }
    }

    color += vec3( 1.0, 0.55, 0.4 ) * 0.35 * glow;
    fragColor = vec4( pow( color / ( 1.0 + 0.3 * color ), vec3( 0.58 ) ), 1.0 );
}
