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

// Ray marching: each ray walks as far as the nearest thing is away, until it is there. Drag to go around the marbles.

#include "ShaderToy.slang"

static const int STEPS = 90;
static const int SHADOW_STEPS = 24;
static const float FAR = 24.0;
static const int MARBLES = 5;

static vec3 sunDirection = normalize( vec3( 0.55, 0.62, -0.42 ) );

vec4 getMarble( int index ) {
    float i = float( index );
    float radius = 0.55 - 0.05 * i;
    float beat = fract( iTime * ( 0.45 + 0.06 * i ) + i * 0.37 );
    float angle = i * 1.2566 + iTime * 0.15;
    return vec4( 1.55 * cos( angle ), radius + 3.2 * beat * ( 1.0 - beat ), 1.55 * sin( angle ), radius );
}

vec3 getMarbleColor( int index ) {
    return 0.55 + 0.45 * cos( float( index ) * 1.35 + vec3( 0.2, 2.1, 4.0 ) );
}

// x: how far the nearest thing is. y: which one it is, -1 for the floor.
vec2 findNearest( vec3 p ) {
    vec2 nearest = vec2( p.y, -1.0 );

    for ( int i = 0; i < MARBLES; ++i ) {
        vec4 marble = getMarble( i );
        float away = length( p - marble.xyz ) - marble.w;

        if ( away < nearest.x ) {
            nearest = vec2( away, float( i ) );
        }
    }

    return nearest;
}

vec2 march( vec3 origin, vec3 direction ) {
    float way = 0.01;

    for ( int i = 0; i < STEPS && way < FAR; ++i ) {
        vec2 nearest = findNearest( origin + direction * way );

        if ( nearest.x < 0.0008 * way ) {
            return vec2( way, nearest.y );
        }

        way += nearest.x;
    }

    return vec2( -1.0, -2.0 );
}

vec3 getNormal( vec3 p ) {
    vec2 e = vec2( 0.001, 0.0 );
    return normalize( vec3(
        findNearest( p + e.xyy ).x - findNearest( p - e.xyy ).x,
        findNearest( p + e.yxy ).x - findNearest( p - e.yxy ).x,
        findNearest( p + e.yyx ).x - findNearest( p - e.yyx ).x ) );
}

// The closer a ray to the sun comes to something, the darker the edge of the shadow.
float getShadow( vec3 p ) {
    float light = 1.0;
    float way = 0.03;

    for ( int i = 0; i < SHADOW_STEPS; ++i ) {
        float away = findNearest( p + sunDirection * way ).x;
        light = min( light, 9.0 * away / way );
        way += clamp( away, 0.03, 0.4 );
    }

    return smoothstep( 0.0, 1.0, max( light, 0.0 ) );
}

vec3 getSky( vec3 direction ) {
    float height = max( direction.y, 0.0 );
    vec3 sky = mix( vec3( 0.95, 0.72, 0.52 ), vec3( 0.20, 0.38, 0.62 ), pow( height, 0.45 ) );
    return sky + vec3( 1.0, 0.75, 0.45 ) * pow( max( dot( direction, sunDirection ), 0.0 ), 90.0 );
}

vec3 shade( vec3 p, vec3 direction, float which ) {
    vec3 normal = which < -0.5 ? vec3( 0.0, 1.0, 0.0 ) : getNormal( p );
    vec2 tile = floor( p.xz * 1.25 );
    vec3 color = which < -0.5 ? mix( vec3( 0.30, 0.27, 0.26 ), vec3( 0.62, 0.57, 0.52 ), mod( tile.x + tile.y, 2.0 ) ) : getMarbleColor( int( which + 0.5 ) );

    float sun = max( dot( normal, sunDirection ), 0.0 ) * getShadow( p + normal * 0.002 );
    float open = clamp( 0.5 + 0.5 * findNearest( p + normal * 0.35 ).x / 0.35, 0.0, 1.0 );
    float shine = pow( max( dot( reflect( direction, normal ), sunDirection ), 0.0 ), 60.0 ) * sun;

    vec3 light = vec3( 1.5, 1.25, 0.95 ) * sun + vec3( 0.28, 0.36, 0.50 ) * ( 0.55 + 0.45 * normal.y ) * open;
    return color * light + shine * ( which < -0.5 ? 0.1 : 1.2 );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;

    vec2 drag = iMouse.z == 0.0 ? vec2( 0.5, 0.36 ) : iMouse.xy / iResolution.xy;
    float angle = 6.2831 * drag.x + 0.08 * iTime;
    float height = mix( 0.06, 1.15, drag.y );
    vec3 target = vec3( 0.0, 0.62, 0.0 );
    vec3 eye = target + 4.9 * vec3( cos( angle ) * cos( height ), sin( height ), sin( angle ) * cos( height ) );

    vec3 forward = normalize( target - eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );
    vec3 up = cross( forward, right );
    vec3 direction = normalize( p.x * right + p.y * up + 1.9 * forward );

    vec3 color = vec3( 0.0 );
    vec3 share = vec3( 1.0 );

    // The ray, and where it goes from there.
    for ( int bounce = 0; bounce < 3; ++bounce ) {
        vec2 hit = march( eye, direction );

        if ( hit.x < 0.0 ) {
            color += share * getSky( direction );
            break;
        }

        vec3 at = eye + direction * hit.x;
        vec3 normal = hit.y < -0.5 ? vec3( 0.0, 1.0, 0.0 ) : getNormal( at );
        float mirror = ( hit.y < -0.5 ? 0.03 : 0.06 ) + ( hit.y < -0.5 ? 0.35 : 0.9 ) * pow( 1.0 - max( dot( normal, -direction ), 0.0 ), 5.0 );

        vec3 seen = mix( shade( at, direction, hit.y ), getSky( vec3( direction.x, 0.0, direction.z ) ), smoothstep( 7.0, FAR, hit.x ) );
        color += share * seen * ( 1.0 - mirror );
        share *= mirror;
        eye = at + normal * 0.004;
        direction = reflect( direction, normal );
    }

    color = color / ( 1.0 + 0.35 * color );
    fragColor = vec4( pow( color, vec3( 0.4545 ) ), 1.0 );
}
