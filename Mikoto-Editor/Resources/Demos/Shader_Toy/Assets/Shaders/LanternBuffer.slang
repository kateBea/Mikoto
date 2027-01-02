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

// Path tracing with fog: light can turn not only at a wall, but anywhere in the air.

#include "ShaderToyBuffer.slang"

static const float MOST = 1800.0;
static const float FAR = 60.0;
static const int BOUNCES = 4;
static const int SAMPLES = 2;
static const float FOG = 0.055;

static const vec3 LANTERN = vec3( 0.0, 1.45, 0.0 );
static const float SHELL = 0.40;
static const float FLAME = 0.035;
static const vec3 POWER = vec3( 15.0, 12.0, 8.5 );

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

// Adds a picture to those before it. alpha counts them. The corner remembers what was dragged, because then all starts again.
vec4 addPicture( vec2 fragCoord, vec3 color ) {
    vec4 corner = texelFetch( iChannel0, ivec2( 0, 0 ), 0 );
    bool restarts = iFrame == 0 || length( corner.xy - iDrag ) > 0.003;

    if ( floor( fragCoord.x ) + floor( fragCoord.y ) < 0.5 ) {
        return restarts ? vec4( iDrag, 0.0, 1.0 ) : corner;
    }

    vec4 before = texelFetch( iChannel0, ivec2( fragCoord ), 0 );
    float count = restarts ? 1.0 : min( before.a + 1.0, MOST );
    return vec4( mix( before.rgb, min( color, vec3( 40.0 ) ), 1.0 / count ), count );
}

// A way off a matte surface: most often straight up from it.
vec3 scatter( vec3 normal ) {
    float turn = 6.2831 * getRandom();
    float up = 2.0 * getRandom() - 1.0;
    float side = sqrt( max( 1.0 - up * up, 0.0 ) );
    return normalize( normal + 0.999 * vec3( side * cos( turn ), side * sin( turn ), up ) );
}

// What the shell of the lantern lets through in a direction: round panes of colored glass, in rows.
vec3 getPane( vec3 way ) {
    float up = acos( clamp( way.y, -1.0, 1.0 ) ) / 3.1416 * 9.0;
    float row = floor( up );
    float count = max( floor( 15.0 * sin( ( row + 0.5 ) * 3.1416 / 9.0 ) + 0.5 ), 3.0 );
    float around = ( atan( way.z, way.x ) / 6.2831 + 0.5 ) * count + 0.5 * mod( row, 2.0 );
    vec2 away = vec2( ( fract( around ) - 0.5 ) * sin( up * 3.1416 / 9.0 ) * 18.0 / count, fract( up ) - 0.5 );
    float kind = mod( floor( around ) * 2.0 + row * 3.0, 5.0 );
    vec3 tint = kind < 1.0 ? vec3( 1.0, 0.16, 0.06 ) : ( kind < 2.0 ? vec3( 0.10, 0.42, 1.0 ) : ( kind < 3.0 ? vec3( 1.0, 0.62, 0.12 ) : ( kind < 4.0 ? vec3( 0.08, 0.85, 0.42 ) : vec3( 1.0, 0.85, 0.62 ) ) ) );
    return length( away ) < 0.30 ? tint : vec3( 0.0 );
}

struct Hit {
    float away;
    vec3 normal;
    vec3 color;
    bool shell;
};

float crossBall( vec3 from, vec3 way, vec3 middle, float radius ) {
    vec3 off = from - middle;
    float half = dot( off, way );
    float inside = half * half - dot( off, off ) + radius * radius;

    if ( inside < 0.0 ) {
        return FAR;
    }

    inside = sqrt( inside );
    float away = -half - inside > 0.0008 ? -half - inside : -half + inside;
    return away > 0.0008 ? away : FAR;
}

// The corner of a room, two balls, and the lantern.
Hit findNext( vec3 from, vec3 way ) {
    Hit hit = { FAR, vec3( 0.0 ), vec3( 0.62, 0.58, 0.54 ), false };
    vec3 walls = vec3( way.x < 0.0 ? -3.4 : 3.4, way.y < 0.0 ? 0.0 : 3.6, way.z < 0.0 ? -6.5 : 2.4 );
    vec3 when = ( walls - from ) / way;
    hit.away = min( when.x, min( when.y, when.z ) );
    hit.normal = hit.away == when.x ? vec3( -sign( way.x ), 0.0, 0.0 ) : ( hit.away == when.y ? vec3( 0.0, -sign( way.y ), 0.0 ) : vec3( 0.0, 0.0, -sign( way.z ) ) );

    vec3 balls[2] = { vec3( -1.35, 0.55, 0.55 ), vec3( 1.25, 0.34, -0.45 ) };
    float sizes[2] = { 0.55, 0.34 };

    for ( int i = 0; i < 2; ++i ) {
        float away = crossBall( from, way, balls[i], sizes[i] );

        if ( away < hit.away ) {
            hit.away = away;
            hit.normal = ( from + way * away - balls[i] ) / sizes[i];
            hit.color = vec3( 0.80, 0.78, 0.74 );
        }
    }

    float away = crossBall( from, way, LANTERN, SHELL );

    if ( away < hit.away ) {
        hit.away = away;
        hit.normal = ( from + way * away - LANTERN ) / SHELL;
        hit.shell = true;
    }

    return hit;
}

// The light of the flame at a place, through the panes and past the balls.
vec3 getFlame( vec3 at, out vec3 toFlame ) {
    vec3 flame = LANTERN + FLAME * scatter( vec3( 0.0, 1.0, 0.0 ) );
    toFlame = flame - at;
    float away = length( toFlame );
    toFlame /= away;
    vec3 pane = getPane( -toFlame );

    if ( pane.x + pane.y + pane.z == 0.0 ) {
        return vec3( 0.0 );
    }

    Hit hit = findNext( at, toFlame );
    return hit.shell || hit.away > away ? POWER * pane * exp( -FOG * away ) / ( away * away ) : vec3( 0.0 );
}

vec3 follow( vec3 from, vec3 way ) {
    vec3 light = vec3( 0.0 );
    vec3 share = vec3( 1.0 );

    for ( int i = 0; i < BOUNCES; ++i ) {
        Hit hit = findNext( from, way );

        // A place in the fog on this way. Places close to the flame are taken more often, because most light comes from there.
        float closest = dot( LANTERN - from, way );
        float off = max( length( from + way * closest - LANTERN ), 0.01 );
        float first = atan( -closest / off );
        float last = atan( ( hit.away - closest ) / off );
        float place = off * tan( mix( first, last, getRandom() ) );
        float walked = closest + place;
        vec3 at = from + way * walked;
        vec3 toFlame;

        if ( length( at - LANTERN ) > SHELL ) {
            light += share * getFlame( at, toFlame ) * FOG * exp( -FOG * walked ) * ( last - first ) * ( off * off + place * place ) / ( off * 12.566 );
        }

        share *= exp( -FOG * hit.away );
        from += way * hit.away;

        if ( hit.shell ) {
            // The panes glow, and the metal between them is dark.
            vec3 pane = getPane( hit.normal );
            light += share * ( pane * ( i == 0 ? 4.5 : 1.2 ) + vec3( 0.03, 0.022, 0.012 ) * ( 1.0 - max( -dot( way, hit.normal ), 0.0 ) ) );
            break;
        }

        share *= hit.color;
        from += hit.normal * 0.001;
        vec3 flame = getFlame( from, toFlame );
        light += share * flame * max( dot( toFlame, hit.normal ), 0.0 ) / 3.1416;
        way = scatter( hit.normal );
    }

    return light;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    startRandom( fragCoord );
    vec3 color = vec3( 0.0 );

    float angle = clamp( 0.18 + 2.0 * iDrag.x, -0.55, 0.55 );
    float height = clamp( 0.02 + 1.0 * iDrag.y, -0.15, 0.32 );
    vec3 target = vec3( 0.0, 1.30, 0.0 );
    vec3 eye = target + 5.2 * vec3( sin( angle ) * cos( height ), sin( height ), -cos( angle ) * cos( height ) );
    vec3 forward = normalize( target - eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );

    for ( int i = 0; i < SAMPLES; ++i ) {
        vec2 p = ( 2.0 * ( fragCoord + vec2( getRandom(), getRandom() ) - 0.5 ) - iResolution.xy ) / iResolution.y;
        color += min( follow( eye, normalize( p.x * right + p.y * cross( forward, right ) + 2.2 * forward ) ), vec3( 9.0 ) );
    }

    fragColor = addPicture( fragCoord, color / float( SAMPLES ) );
}
