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

// A Mandelbulb, a fractal in three dimensions. Drag to go around it.

#include "ShaderToy.slang"

static const int STEPS = 96;
static const int TURNS = 8;
static const float FAR = 6.0;

// How far the surface is at least. The smallest distance to the middle on the way colors it.
float findSurface( vec3 p, out float trap ) {
    float power = 7.0 + 1.6 * sin( iTime * 0.17 );
    vec3 z = p;
    float slope = 1.0;
    float radius = length( z );
    trap = 1.0;

    for ( int i = 0; i < TURNS && radius < 1.8; ++i ) {
        float polar = acos( clamp( z.y / radius, -1.0, 1.0 ) ) * power;
        float around = atan( z.z, z.x ) * power;
        float grown = pow( radius, power - 1.0 );

        slope = power * grown * slope + 1.0;
        z = grown * radius * vec3( sin( polar ) * cos( around ), cos( polar ), sin( polar ) * sin( around ) ) + p;
        radius = length( z );
        trap = min( trap, radius );
    }

    return 0.5 * log( radius ) * radius / slope;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;

    vec2 drag = iMouse.z == 0.0 ? vec2( 0.1, 0.62 ) : iMouse.xy / iResolution.xy;
    float angle = 6.2831 * drag.x + 0.12 * iTime;
    float height = 1.4 * ( 2.0 * drag.y - 1.0 );
    vec3 eye = 2.55 * vec3( cos( angle ) * cos( height ), sin( height ), sin( angle ) * cos( height ) );

    vec3 forward = -normalize( eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );
    vec3 up = cross( forward, right );
    vec3 direction = normalize( p.x * right + p.y * up + 1.9 * forward );

    float trap = 1.0;
    float way = 1.0;
    float taken = 0.0;
    bool isHit = false;

    for ( int i = 0; i < STEPS && way < FAR; ++i ) {
        float away = findSurface( eye + direction * way, trap );
        taken = float( i );

        // A detail smaller than a pixel isn't worth finding.
        if ( away < way / ( 1.9 * iResolution.y ) ) {
            isHit = true;
            break;
        }

        way += away;
    }

    vec3 color = mix( vec3( 0.05, 0.035, 0.08 ), vec3( 0.005, 0.006, 0.02 ), length( p ) * 0.6 );
    color += vec3( 0.9, 0.35, 0.12 ) * 0.0008 * taken;

    if ( isHit ) {
        vec3 at = eye + direction * way;
        float unused;
        vec2 e = vec2( 0.0009 * way, 0.0 );
        vec3 normal = normalize( vec3(
            findSurface( at + e.xyy, unused ) - findSurface( at - e.xyy, unused ),
            findSurface( at + e.yxy, unused ) - findSurface( at - e.yxy, unused ),
            findSurface( at + e.yyx, unused ) - findSurface( at - e.yyx, unused ) ) );

        vec3 sun = normalize( 0.7 * right + 0.8 * up - 0.5 * forward );
        float light = max( dot( normal, sun ), 0.0 );
        float back = max( dot( normal, normalize( -right + 0.2 * up + 0.4 * forward ) ), 0.0 );

        // The more steps a ray needed, the deeper the crease.
        float open = 1.0 / ( 1.0 + 0.0022 * taken * taken );
        vec3 skin = mix( vec3( 0.55, 0.05, 0.10 ), vec3( 1.0, 0.42, 0.10 ), smoothstep( 0.35, 0.75, trap ) );
        skin = mix( skin, vec3( 1.0, 0.86, 0.55 ), smoothstep( 0.72, 1.0, trap ) );

        color = skin * ( vec3( 1.5, 1.2, 0.9 ) * light + vec3( 0.20, 0.45, 1.3 ) * back + 0.10 ) * open;
        color += 0.25 * pow( max( dot( reflect( direction, normal ), sun ), 0.0 ), 24.0 ) * open;
    }

    fragColor = vec4( pow( 1.0 - exp( -1.5 * color ), vec3( 0.4545 ) ), 1.0 );
}
