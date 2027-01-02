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

// Every pixel looks around in a few directions of chance, and takes the average of what it sees. Old pictures fade slowly,
// so that the lamps can move. alpha says what is here: 0 air, 1 a wall.

#include "ShaderToyBuffer.slang"

static const int RAYS = 7;
static const int STEPS = 48;
static const int BOUNCES = 4;
static const int LAMPS = 4;

static uint seed = 0u;

// A new number from 0 to 1 each time.
float getRandom() {
    seed = seed * 747796405u + 2891336453u;
    uint word = ( ( seed >> ( ( seed >> 28u ) + 4u ) ) ^ seed ) * 277803737u;
    return float( ( word >> 22u ) ^ word ) / 4294967296.0;
}

void startRandom( vec2 fragCoord ) {
    seed = uint( fragCoord.x ) * 1973u + uint( fragCoord.y ) * 9277u + uint( iFrame ) * 26699u + 1u;
    getRandom();
}

float getBox( vec2 p, vec2 middle, vec2 size, float angle ) {
    p = mat2( cos( angle ), sin( angle ), -sin( angle ), cos( angle ) ) * ( p - middle );
    vec2 away = abs( p ) - size;
    return length( max( away, 0.0 ) ) + min( max( away.x, away.y ), 0.0 );
}

vec3 getLamp( int index ) {
    float i = float( index );

    if ( index == LAMPS - 1 ) {
        return iMouse.z > 0.0 ? vec3( ( 2.0 * iMouse.xy - iResolution.xy ) / iResolution.y, 0.065 ) : vec3( 99.0, 99.0, 0.01 );
    }

    return vec3( 1.25 * sin( iTime * ( 0.19 + 0.05 * i ) + i * 2.1 ), 0.72 * sin( iTime * ( 0.27 - 0.04 * i ) + i * 1.3 ), 0.060 );
}

vec3 getLampColor( int index ) {
    static const vec3 COLORS[LAMPS] = { vec3( 1.0, 0.34, 0.10 ), vec3( 0.12, 0.45, 1.0 ), vec3( 0.25, 1.0, 0.38 ), vec3( 1.0, 0.92, 0.78 ) };
    return COLORS[index] * 15.0;
}

// x: how far the nearest thing is. y: what: 0 a wall, 1 a mirror, 2 and more a lamp.
vec2 findNearest( vec2 p ) {
    vec2 nearest = vec2( 9.0, 0.0 );

    for ( int i = 0; i < 6; ++i ) {
        float n = float( i );
        float pillar = length( p - vec2( -1.35 + 0.54 * n, 0.52 * ( mod( n, 2.0 ) * 2.0 - 1.0 ) + 0.08 * sin( n * 3.0 ) ) ) - 0.085;
        nearest.x = min( nearest.x, pillar );
    }

    nearest.x = min( nearest.x, getBox( p, vec2( -0.72, 0.02 ), vec2( 0.20, 0.035 ), 0.7 + 0.1 * iTime ) );
    nearest.x = min( nearest.x, getBox( p, vec2( 0.0, 0.05 ), vec2( 0.13, 0.13 ), 0.4 - 0.13 * iTime ) );

    float mirror = getBox( p, vec2( 0.80, -0.02 ), vec2( 0.26, 0.022 ), 1.0 + 0.16 * iTime );

    if ( mirror < nearest.x ) {
        nearest = vec2( mirror, 1.0 );
    }

    for ( int i = 0; i < LAMPS; ++i ) {
        vec3 lamp = getLamp( i );
        float away = length( p - lamp.xy ) - lamp.z;

        if ( away < nearest.x ) {
            nearest = vec2( away, 2.0 + float( i ) );
        }
    }

    return nearest;
}

vec2 getNormal( vec2 p ) {
    vec2 e = vec2( 0.001, 0.0 );
    return normalize( vec2( findNearest( p + e.xy ).x - findNearest( p - e.xy ).x, findNearest( p + e.yx ).x - findNearest( p - e.yx ).x ) );
}

vec3 follow( vec2 from, vec2 way ) {
    vec3 share = vec3( 1.0 );

    for ( int i = 0; i < BOUNCES; ++i ) {
        vec2 hit = vec2( 1.0, 0.0 );
        float walked = 0.0;

        for ( int k = 0; k < STEPS && walked < 4.5; ++k ) {
            hit = findNearest( from );

            if ( hit.x < 0.0012 ) {
                break;
            }

            from += way * hit.x;
            walked += hit.x;
        }

        if ( hit.x >= 0.0012 ) {
            return share * vec3( 0.010, 0.012, 0.020 );
        }

        if ( hit.y > 1.5 ) {
            return share * getLampColor( int( hit.y - 1.5 ) );
        }

        vec2 normal = getNormal( from );

        if ( hit.y > 0.5 ) {
            way = reflect( way, normal );
            share *= 0.95;
        }
        else {
            // Back from a matte wall, most often straight.
            float side = 2.0 * getRandom() - 1.0;
            way = sqrt( 1.0 - side * side ) * normal + side * vec2( -normal.y, normal.x );
            share *= vec3( 0.62, 0.58, 0.55 );
        }

        from += normal * 0.004;
    }

    return vec3( 0.0 );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    startRandom( fragCoord );
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    vec2 here = findNearest( p );
    vec3 color = vec3( 0.0 );
    float solid = 0.0;

    if ( here.x < 0.0 ) {
        // Inside of things: lamps shine, mirrors gleam, walls show the light at their edge.
        solid = 1.0;

        if ( here.y > 1.5 ) {
            color = getLampColor( int( here.y - 1.5 ) );
        }
        else {
            vec2 normal = getNormal( p );
            vec2 edge = p - normal * ( here.x - 0.004 );
            float deep = exp( here.x * 42.0 );

            for ( int i = 0; i < 3; ++i ) {
                float side = 2.0 * getRandom() - 1.0;
                color += follow( edge, sqrt( 1.0 - side * side ) * normal + side * vec2( -normal.y, normal.x ) ) / 3.0;
            }

            color = color * ( here.y > 0.5 ? 1.0 : 0.8 * deep ) + ( here.y > 0.5 ? 0.06 : 0.012 );
        }
    }
    else {
        for ( int i = 0; i < RAYS; ++i ) {
            float angle = 6.2831 * ( float( i ) + getRandom() ) / float( RAYS );
            color += min( follow( p, vec2( cos( angle ), sin( angle ) ) ), vec3( 15.0 ) ) / float( RAYS );
        }
    }

    vec4 before = texelFetch( iChannel0, ivec2( fragCoord ), 0 );
    float fresh = iFrame == 0 || abs( before.a - solid ) > 0.5 ? 1.0 : 0.07;
    fragColor = vec4( mix( before.rgb, color, fresh ), solid );
}
