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

// Path tracing: every frame sends a ray through each pixel and lets it bounce about the room as light does. All frames
// together are the picture.

#include "ShaderToyBuffer.slang"

static const float MOST = 1800.0;
static const float FAR = 1e4;
static const int BOUNCES = 9;
static const int SAMPLES = 2;

static const int MATTE = 0;
static const int METAL = 1;
static const int GLASS = 2;
static const int LAMP = 3;

static const vec3 ROOM = vec3( 1.7, 1.15, 1.5 );
static const vec2 LAMP_SIZE = vec2( 0.42, 0.34 );
static const vec3 LAMP_LIGHT = vec3( 17.0, 13.0, 8.6 );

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

struct Hit {
    float away;
    vec3 normal;
    vec3 color;
    int kind;
    float rough;
};

void addBall( inout Hit hit, vec3 from, vec3 way, vec3 middle, float radius, vec3 color, int kind, float rough ) {
    vec3 off = from - middle;
    float half = dot( off, way );
    float inside = half * half - dot( off, off ) + radius * radius;

    if ( inside < 0.0 ) {
        return;
    }

    inside = sqrt( inside );
    float away = -half - inside > 0.0005 ? -half - inside : -half + inside;

    if ( away > 0.0005 && away < hit.away ) {
        hit = { away, ( from + way * away - middle ) / radius, color, kind, rough };
    }
}

// A box that is turned around the upright axis.
void addBox( inout Hit hit, vec3 from, vec3 way, vec3 middle, vec3 size, float angle, vec3 color, int kind, float rough ) {
    mat2 turn = mat2( cos( angle ), sin( angle ), -sin( angle ), cos( angle ) );
    vec3 o = from - middle;
    vec3 d = way;
    o.xz = turn * o.xz;
    d.xz = turn * d.xz;
    vec3 scale = 1.0 / d;
    vec3 near = -scale * o - abs( scale ) * size;
    vec3 far = -scale * o + abs( scale ) * size;
    float a = max( near.x, max( near.y, near.z ) );
    float b = min( far.x, min( far.y, far.z ) );

    if ( a > b || a < 0.0005 || a > hit.away ) {
        return;
    }

    vec3 normal = a == near.x ? vec3( -sign( d.x ), 0.0, 0.0 ) : ( a == near.y ? vec3( 0.0, -sign( d.y ), 0.0 ) : vec3( 0.0, 0.0, -sign( d.z ) ) );
    normal.xz = normal.xz * turn;
    hit = { a, normal, color, kind, rough };
}

Hit findNext( vec3 from, vec3 way ) {
    // The walls, seen from inside. The one behind the eye is missing.
    vec3 scale = 1.0 / way;
    vec3 far = -scale * from + abs( scale ) * ROOM;
    float away = min( far.x, min( far.y, far.z ) );
    vec3 at = from + way * away;
    vec3 normal = away == far.x ? vec3( -sign( way.x ), 0.0, 0.0 ) : ( away == far.y ? vec3( 0.0, -sign( way.y ), 0.0 ) : vec3( 0.0, 0.0, -sign( way.z ) ) );
    Hit hit = { away, normal, vec3( 0.74, 0.71, 0.66 ), MATTE, 1.0 };

    if ( away == far.x ) {
        hit.color = way.x < 0.0 ? vec3( 0.72, 0.13, 0.07 ) : vec3( 0.06, 0.32, 0.42 );
    }

    if ( away == far.z && way.z < 0.0 ) {
        hit.away = FAR;
    }

    if ( away == far.y && way.y < 0.0 ) {
        vec2 tile = floor( at.xz * 2.6 + 0.3 );
        hit.color = mix( vec3( 0.70, 0.66, 0.60 ), vec3( 0.20, 0.17, 0.15 ), mod( tile.x + tile.y, 2.0 ) );
    }

    if ( away == far.y && way.y > 0.0 && abs( at.x ) < LAMP_SIZE.x && abs( at.z ) < LAMP_SIZE.y ) {
        hit.kind = LAMP;
    }

    addBall( hit, from, way, vec3( -0.72, -ROOM.y + 0.46, 0.25 ), 0.46, vec3( 1.0, 0.72, 0.34 ), METAL, 0.06 );
    addBall( hit, from, way, vec3( 0.30, -ROOM.y + 0.36, -0.48 ), 0.36, vec3( 1.0 ), GLASS, 0.0 );
    addBall( hit, from, way, vec3( -0.28, -ROOM.y + 0.17, -0.80 ), 0.17, vec3( 0.85, 0.22, 0.30 ), MATTE, 1.0 );
    addBall( hit, from, way, vec3( 0.94, -ROOM.y + 0.14, -0.78 ), 0.14, vec3( 0.95, 0.95, 0.97 ), METAL, 0.0 );
    addBox( hit, from, way, vec3( 0.84, -ROOM.y + 0.66, 0.62 ), vec3( 0.34, 0.66, 0.34 ), 0.38, vec3( 0.78, 0.76, 0.72 ), MATTE, 1.0 );
    addBall( hit, from, way, vec3( 0.84, -ROOM.y + 1.32 + 0.22, 0.62 ), 0.22, vec3( 0.85, 1.0, 0.92 ), GLASS, 0.0 );
    return hit;
}

// Follows one ray, and returns the light that comes back along it.
vec3 follow( vec3 from, vec3 way ) {
    vec3 light = vec3( 0.0 );
    vec3 share = vec3( 1.0 );
    bool sees = true;

    for ( int i = 0; i < BOUNCES; ++i ) {
        Hit hit = findNext( from, way );

        if ( hit.away >= FAR ) {
            break;
        }

        if ( hit.kind == LAMP ) {
            // After a matte surface, the lamp is counted already.
            light += sees ? share * LAMP_LIGHT : vec3( 0.0 );
            break;
        }

        from += way * hit.away;

        if ( hit.kind == GLASS ) {
            bool inside = dot( way, hit.normal ) > 0.0;
            vec3 normal = inside ? -hit.normal : hit.normal;
            float ratio = inside ? 1.5 : 1.0 / 1.5;
            float side = -dot( way, normal );

            if ( getRandom() < getMirror( side, ratio ) ) {
                way = reflect( way, normal );
            }
            else {
                way = normalize( ratio * way + ( ratio * side - sqrt( max( 1.0 - ratio * ratio * ( 1.0 - side * side ), 0.0 ) ) ) * normal );
                share *= hit.color;
            }

            sees = true;
            continue;
        }

        if ( hit.kind == METAL ) {
            way = normalize( reflect( way, hit.normal ) + hit.rough * scatter( hit.normal ) );
            share *= hit.color;
            sees = true;
            continue;
        }

        share *= hit.color;

        // Straight to a place on the lamp, if nothing is in between.
        vec3 lamp = vec3( LAMP_SIZE.x * ( 2.0 * getRandom() - 1.0 ), ROOM.y - 0.001, LAMP_SIZE.y * ( 2.0 * getRandom() - 1.0 ) );
        vec3 toLamp = lamp - from;
        float square = dot( toLamp, toLamp );
        toLamp /= sqrt( square );
        float facing = dot( toLamp, hit.normal );

        if ( facing > 0.0 && findNext( from + hit.normal * 0.001, toLamp ).kind == LAMP ) {
            light += share * LAMP_LIGHT * facing * toLamp.y * 4.0 * LAMP_SIZE.x * LAMP_SIZE.y / ( 3.1416 * square );
        }

        way = scatter( hit.normal );
        from += hit.normal * 0.001;
        sees = false;

        // Weak ones end by chance, and the others carry their light.
        float stays = clamp( max( share.r, max( share.g, share.b ) ), 0.05, 1.0 );

        if ( i > 2 ) {
            if ( getRandom() > stays ) {
                break;
            }

            share /= stays;
        }
    }

    return light;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    startRandom( fragCoord );
    vec3 color = vec3( 0.0 );

    vec3 target = vec3( 0.0, -0.18, 0.0 );
    float angle = clamp( 1.3 * iDrag.x, -0.42, 0.42 );
    float height = clamp( 0.06 + 0.6 * iDrag.y, -0.18, 0.20 );
    vec3 eye = target + 4.55 * vec3( sin( angle ) * cos( height ), sin( height ), -cos( angle ) * cos( height ) );
    vec3 forward = normalize( target - eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );

    for ( int i = 0; i < SAMPLES; ++i ) {
        vec2 p = ( 2.0 * ( fragCoord + vec2( getRandom(), getRandom() ) - 0.5 ) - iResolution.xy ) / iResolution.y;
        vec3 way = normalize( p.x * right + p.y * cross( forward, right ) + 2.55 * forward );

        // Into the room first: the eye stands in front of it.
        float enter = ( -ROOM.z - eye.z ) / way.z;
        vec3 at = eye + way * enter;

        if ( abs( at.x ) < ROOM.x && abs( at.y ) < ROOM.y ) {
            color += min( follow( at + way * 0.001, way ), vec3( 12.0 ) );
        }
        else {
            color += vec3( 0.002 );
        }
    }

    fragColor = addPicture( fragCoord, color / float( SAMPLES ) );
}
