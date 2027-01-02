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

// Path tracing in a field of balls. They stand in a grid, so a ray only asks those in the cells that it crosses.

#include "ShaderToyBuffer.slang"

static const float MOST = 1800.0;
static const float FAR = 1e4;
static const int BOUNCES = 7;
static const int CELLS = 34;
static const int SAMPLES = 2;

static const int MATTE = 0;
static const int METAL = 1;
static const int GLASS = 2;

static vec3 sunWay = normalize( vec3( -0.55, 0.52, 0.42 ) );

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

// How much of the light a surface of glass throws back. side: cosine toward it. ratio: from which to which material.
float getMirror( float side, float ratio ) {
    float other = 1.0 - ratio * ratio * ( 1.0 - side * side );

    if ( other <= 0.0 ) {
        return 1.0;
    }

    other = sqrt( other );
    float a = ( ratio * side - other ) / ( ratio * side + other );
    float b = ( side - ratio * other ) / ( side + ratio * other );
    return 0.5 * ( a * a + b * b );
}

// A way off a matte surface: most often straight up from it.
vec3 scatter( vec3 normal ) {
    float turn = 6.2831 * getRandom();
    float up = 2.0 * getRandom() - 1.0;
    float side = sqrt( max( 1.0 - up * up, 0.0 ) );
    return normalize( normal + 0.999 * vec3( side * cos( turn ), side * sin( turn ), up ) );
}

float getChance( vec2 cell ) {
    return fract( sin( dot( cell, vec2( 127.1, 311.7 ) ) ) * 43758.5453 );
}

struct Hit {
    float away;
    vec3 normal;
    vec3 color;
    int kind;
    float rough;
};

bool crossBall( inout Hit hit, vec3 from, vec3 way, vec3 middle, float radius ) {
    vec3 off = from - middle;
    float half = dot( off, way );
    float inside = half * half - dot( off, off ) + radius * radius;

    if ( inside < 0.0 ) {
        return false;
    }

    inside = sqrt( inside );
    float away = -half - inside > 0.0008 ? -half - inside : -half + inside;

    if ( away < 0.0008 || away > hit.away ) {
        return false;
    }

    hit.away = away;
    hit.normal = ( from + way * away - middle ) / radius;
    return true;
}

Hit findNext( vec3 from, vec3 way ) {
    Hit hit = { FAR, vec3( 0.0, 1.0, 0.0 ), vec3( 0.0 ), MATTE, 1.0 };

    if ( way.y < 0.0 ) {
        hit.away = -from.y / way.y;
        vec2 at = from.xz + way.xz * hit.away;
        vec2 tile = floor( at * 0.5 );
        hit.color = mix( vec3( 0.52, 0.49, 0.45 ), vec3( 0.40, 0.38, 0.36 ), mod( tile.x + tile.y, 2.0 ) );
    }

    // Three large ones.
    static const vec3 MIDDLES[3] = { vec3( -2.6, 1.0, 1.1 ), vec3( 0.0, 1.0, 0.0 ), vec3( 2.5, 1.0, -1.0 ) };

    for ( int i = 0; i < 3; ++i ) {
        if ( crossBall( hit, from, way, MIDDLES[i], 1.0 ) ) {
            hit.kind = i == 0 ? MATTE : ( i == 1 ? GLASS : METAL );
            hit.color = i == 0 ? vec3( 0.08, 0.24, 0.42 ) : ( i == 1 ? vec3( 1.0 ) : vec3( 0.96, 0.72, 0.50 ) );
            hit.rough = i == 2 ? 0.0 : 1.0;
        }
    }

    // The small ones are below 0.52, so only that part of the way counts.
    float begin = 0.0;
    float end = hit.away;

    if ( from.y > 0.52 ) {
        if ( way.y >= 0.0 ) {
            return hit;
        }

        begin = ( 0.52 - from.y ) / way.y;
    }
    else if ( way.y > 0.0 ) {
        end = min( end, ( 0.52 - from.y ) / way.y );
    }

    vec2 start = from.xz + way.xz * begin;
    vec2 cell = floor( start );
    vec2 stride = vec2( way.x < 0.0 ? -1.0 : 1.0, way.z < 0.0 ? -1.0 : 1.0 );
    vec2 scale = 1.0 / max( abs( way.xz ), 1e-6 );
    vec2 next = begin + ( stride * ( cell - start ) + 0.5 * stride + 0.5 ) * scale;

    for ( int i = 0; i < CELLS && begin < min( end, hit.away ); ++i ) {
        float chance = getChance( cell );

        if ( chance > 0.13 && dot( cell, cell ) < 900.0 ) {
            float radius = 0.13 + 0.12 * getChance( cell + 3.0 );
            vec2 shift = ( 0.5 - radius ) * ( 2.0 * vec2( getChance( cell + 5.0 ), getChance( cell + 7.0 ) ) - 1.0 );
            vec3 middle = vec3( cell.x + 0.5 + shift.x, radius, cell.y + 0.5 + shift.y );
            bool free = true;

            for ( int k = 0; k < 3; ++k ) {
                free = free && length( middle - MIDDLES[k] * vec3( 1.0, 0.0, 1.0 ) ) > 0.75 + radius;
            }

            if ( free && crossBall( hit, from, way, middle, radius ) ) {
                float which = getChance( cell + 11.0 );
                vec3 tint = 0.5 + 0.5 * cos( 6.2831 * ( getChance( cell + 13.0 ) + vec3( 0.0, 0.33, 0.67 ) ) );
                hit.kind = which < 0.66 ? MATTE : ( which < 0.87 ? METAL : GLASS );
                hit.color = hit.kind == MATTE ? tint * tint * 0.85 : ( hit.kind == METAL ? 0.55 + 0.42 * tint : vec3( 1.0 ) );
                hit.rough = hit.kind == METAL ? 0.35 * getChance( cell + 17.0 ) : 1.0;
            }
        }

        // To the cell beside this one that the ray enters first.
        if ( next.x < next.y ) {
            begin = next.x;
            next.x += scale.x;
            cell.x += stride.x;
        }
        else {
            begin = next.y;
            next.y += scale.y;
            cell.y += stride.y;
        }
    }

    return hit;
}

vec3 getSky( vec3 way ) {
    vec3 sky = mix( vec3( 0.95, 0.70, 0.52 ), vec3( 0.18, 0.34, 0.68 ), pow( max( way.y, 0.0 ), 0.45 ) ) * 0.85;
    return sky + vec3( 1.0, 0.62, 0.30 ) * 0.8 * pow( max( dot( way, sunWay ), 0.0 ), 12.0 );
}

vec3 follow( vec3 from, vec3 way ) {
    vec3 light = vec3( 0.0 );
    vec3 share = vec3( 1.0 );
    bool sees = true;

    for ( int i = 0; i < BOUNCES; ++i ) {
        Hit hit = findNext( from, way );

        if ( hit.away >= FAR ) {
            light += share * ( getSky( way ) + ( sees ? vec3( 60.0, 44.0, 26.0 ) * smoothstep( 0.9990, 0.9994, dot( way, sunWay ) ) : vec3( 0.0 ) ) );
            break;
        }

        from += way * hit.away;

        if ( hit.kind == GLASS ) {
            bool inside = dot( way, hit.normal ) > 0.0;
            vec3 normal = inside ? -hit.normal : hit.normal;
            float ratio = inside ? 1.5 : 1.0 / 1.5;
            float side = -dot( way, normal );
            way = getRandom() < getMirror( side, ratio ) ? reflect( way, normal )
                : normalize( ratio * way + ( ratio * side - sqrt( max( 1.0 - ratio * ratio * ( 1.0 - side * side ), 0.0 ) ) ) * normal );
            sees = true;
            continue;
        }

        vec3 normal = hit.normal;

        // Matte balls are varnished: some light comes back from the surface.
        bool shines = hit.kind == MATTE && normal.y < 0.9999 && getRandom() < 0.04 + 0.96 * pow( 1.0 - max( -dot( way, normal ), 0.0 ), 5.0 );

        if ( hit.kind == METAL || shines ) {
            way = reflect( way, normal );
            way = shines ? way : normalize( way + hit.rough * scatter( normal ) );
            share *= shines ? vec3( 1.0 ) : hit.color;
            from += normal * 0.001;
            sees = true;

            if ( dot( way, normal ) <= 0.0 ) {
                break;
            }

            continue;
        }

        share *= hit.color;
        from += normal * 0.001;

        // Straight to a place on the sun.
        vec3 sun = normalize( sunWay + 0.030 * scatter( sunWay ) );
        float facing = dot( sun, normal );

        if ( facing > 0.0 && findNext( from, sun ).away >= FAR ) {
            light += share * vec3( 2.9, 2.15, 1.35 ) * facing;
        }

        way = scatter( normal );
        sees = false;
    }

    return light;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    startRandom( fragCoord );
    vec3 color = vec3( 0.0 );

    float angle = 0.42 + 4.0 * iDrag.x;
    float height = clamp( 0.17 + 1.2 * iDrag.y, 0.03, 1.3 );
    vec3 target = vec3( 0.0, 0.62, 0.0 );
    vec3 eye = target + 9.5 * vec3( sin( angle ) * cos( height ), sin( height ), -cos( angle ) * cos( height ) );
    vec3 forward = normalize( target - eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );
    vec3 up = cross( forward, right );

    for ( int i = 0; i < SAMPLES; ++i ) {
        vec2 p = ( 2.0 * ( fragCoord + vec2( getRandom(), getRandom() ) - 0.5 ) - iResolution.xy ) / iResolution.y;
        vec3 way = normalize( p.x * right + p.y * up + 2.9 * forward );

        // The lens has a size, and only what is as far away as the ball in the middle stays sharp.
        float turn = 6.2831 * getRandom();
        vec3 from = eye + 0.085 * sqrt( getRandom() ) * ( cos( turn ) * right + sin( turn ) * up );
        vec3 sharp = eye + way * 9.0 / dot( way, forward );
        color += min( follow( from, normalize( sharp - from ) ), vec3( 14.0 ) );
    }

    fragColor = addPicture( fragCoord, color / float( SAMPLES ) );
}
