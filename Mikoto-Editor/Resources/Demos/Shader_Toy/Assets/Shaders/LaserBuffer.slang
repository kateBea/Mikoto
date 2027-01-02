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

// Follows a laser through glass, and then the eye's rays through the same glass, both in the same color of light. Where an
// eye's ray passes close to the laser, the fog there shines.

#include "ShaderToyBuffer.slang"

static const float MOST = 1800.0;
static const float FAR = 30.0;
static const int PARTS = 9;
static const int BENDS = 9;
static const float BEAM = 0.016;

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

// What a color of light looks like, from its length in micrometers. All of them together are white.
vec3 getTint( float length_ ) {
    vec3 away = ( vec3( length_ ) - vec3( 0.600, 0.545, 0.455 ) ) / vec3( 0.045, 0.040, 0.025 );
    vec3 tint = exp( -0.5 * away * away ) / vec3( 0.434, 0.334, 0.209 );
    float violet = ( length_ - 0.430 ) / 0.020;
    return tint + vec3( 0.35 * exp( -0.5 * violet * violet ) / 0.434, 0.0, 0.0 );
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

vec3 turnAround( vec3 p, float angle ) {
    p.xz = mat2( cos( angle ), sin( angle ), -sin( angle ), cos( angle ) ) * p.xz;
    return p;
}

// Where a ray goes into and out of an upright prism with so many sides, standing on the floor.
// Returns both distances, and the normals at them.
vec2 crossPrism( vec3 from, vec3 way, int sides, float wide, float tall, out vec3 normalIn, out vec3 normalOut ) {
    vec2 hit = vec2( -FAR, FAR );
    normalIn = vec3( 0.0 );
    normalOut = vec3( 0.0 );

    for ( int i = 0; i < sides + 2; ++i ) {
        float angle = 6.2831 * float( i ) / float( sides );
        vec3 normal = i < sides ? vec3( cos( angle ), 0.0, sin( angle ) ) : vec3( 0.0, i == sides ? 1.0 : -1.0, 0.0 );
        float away = i < sides ? wide : ( i == sides ? tall : 0.0 );
        float speed = dot( normal, way );
        float left = away - dot( normal, from );

        if ( abs( speed ) < 1e-6 ) {
            if ( left < 0.0 ) {
                return vec2( FAR, -FAR );
            }

            continue;
        }

        float when = left / speed;

        if ( speed < 0.0 && when > hit.x ) {
            hit.x = when;
            normalIn = normal;
        }

        if ( speed > 0.0 && when < hit.y ) {
            hit.y = when;
            normalOut = normal;
        }
    }

    return hit;
}

vec2 crossBall( vec3 from, vec3 way, vec3 middle, float radius ) {
    vec3 off = from - middle;
    float half = dot( off, way );
    float inside = half * half - dot( off, off ) + radius * radius;
    return inside < 0.0 ? vec2( FAR, -FAR ) : vec2( -half - sqrt( inside ), -half + sqrt( inside ) );
}

struct Hit {
    float away;
    vec3 normal;
    bool glass;
    bool inside;
};

void takeNearer( inout Hit hit, vec2 when, vec3 normalIn, vec3 normalOut, float angle ) {
    if ( when.x > when.y ) {
        return;
    }

    bool inside = when.x < 0.0005;
    float away = inside ? when.y : when.x;

    if ( away > 0.0005 && away < hit.away ) {
        hit.away = away;
        hit.normal = turnAround( inside ? normalOut : normalIn, -angle );
        hit.glass = true;
        hit.inside = inside;
    }
}

// The next thing on the way: glass, or the floor.
Hit findNext( vec3 from, vec3 way ) {
    Hit hit = { FAR, vec3( 0.0, 1.0, 0.0 ), false, false };

    if ( way.y < 0.0 ) {
        hit.away = min( -from.y / way.y, FAR );
    }

    // Each one: its place, its turn, how many sides, how wide and how tall.
    static const vec3 PLACES[4] = { vec3( -1.25, 0.0, 0.0 ), vec3( -2.05, 0.0, -1.25 ), vec3( 1.75, 0.0, -0.55 ), vec3( 0.55, 0.0, 1.35 ) };
    static const float TURNS[4] = { 0.28, 0.75, 0.35, 0.1 };
    static const int SIDES[4] = { 3, 4, 4, 6 };
    static const float WIDE[4] = { 0.27, 0.40, 0.34, 0.26 };
    static const float TALL[4] = { 0.95, 0.62, 0.50, 1.15 };

    for ( int i = 0; i < 4; ++i ) {
        float angle = TURNS[i] + ( i == 0 ? 3.0 * iDrag.x : 0.0 );
        vec3 normalIn;
        vec3 normalOut;
        vec2 when = crossPrism( turnAround( from - PLACES[i], angle ), turnAround( way, angle ), SIDES[i], WIDE[i], TALL[i], normalIn, normalOut );
        takeNearer( hit, when, normalIn, normalOut, angle );
    }

    vec3 middle = vec3( 0.75, 0.40, 0.10 );
    vec2 when = crossBall( from, way, middle, 0.40 );
    takeNearer( hit, when, normalize( from + way * when.x - middle ), normalize( from + way * when.y - middle ), 0.0 );
    return hit;
}

// Through the glass or back from it, as chance has it.
vec3 bendWay( vec3 way, Hit hit, float glass ) {
    vec3 normal = hit.inside ? -hit.normal : hit.normal;
    float ratio = hit.inside ? glass : 1.0 / glass;
    float side = max( -dot( way, normal ), 0.0 );

    if ( getRandom() < getMirror( side, ratio ) ) {
        return reflect( way, normal );
    }

    return normalize( ratio * way + ( ratio * side - sqrt( max( 1.0 - ratio * ratio * ( 1.0 - side * side ), 0.0 ) ) ) * normal );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    startRandom( fragCoord );
    float color = mix( 0.40, 0.68, getRandom() );

    // Short waves bend more. Real glass does it less, which would need a larger room.
    float glass = 1.38 + 0.034 / ( color * color );

    // The laser, which comes down a little, so that it ends on the floor.
    vec3 starts[PARTS];
    vec3 ends[PARTS];
    int parts = 0;
    vec3 from = vec3( -5.2, 0.52, -0.62 );
    vec3 way = normalize( vec3( 3.95, -0.10, 0.60 ) );
    bool landed = false;

    for ( int i = 0; i < PARTS; ++i ) {
        Hit hit = findNext( from, way );
        starts[i] = from;
        ends[i] = from + way * hit.away;
        parts = i + 1;
        landed = !hit.glass && hit.away < FAR;

        if ( !hit.glass ) {
            break;
        }

        from = ends[i];
        way = bendWay( way, hit, glass );
    }

    // The eye.
    vec2 p = ( 2.0 * ( fragCoord + vec2( getRandom(), getRandom() ) - 0.5 ) - iResolution.xy ) / iResolution.y;
    float height = clamp( 0.72 + 0.9 * iDrag.y, 0.25, 1.35 );
    vec3 target = vec3( 0.15, 0.10, 0.05 );
    vec3 eye = target + 5.0 * vec3( -0.28 * cos( height ), sin( height ), -cos( height ) );
    vec3 forward = normalize( target - eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );
    way = normalize( p.x * right + p.y * cross( forward, right ) + 1.9 * forward );
    from = eye;

    float light = 0.0;
    float share = 1.0;

    for ( int i = 0; i < BENDS; ++i ) {
        Hit hit = findNext( from, way );

        // How closely this part of the way passes each part of the laser.
        for ( int k = 0; k < parts; ++k ) {
            vec3 beam = ends[k] - starts[k];
            float size = length( beam );
            beam /= max( size, 1e-5 );
            vec3 off = from - starts[k];
            float along = dot( way, beam );
            float flat_ = max( 1.0 - along * along, 1e-4 );
            float onWay = ( along * dot( off, beam ) - dot( off, way ) ) / flat_;
            float onBeam = dot( off, beam ) + onWay * along;

            if ( onWay > 0.0 && onWay < hit.away && onBeam > 0.0 && onBeam < size ) {
                float away = length( off + way * onWay - beam * onBeam ) / BEAM;
                light += share * ( 1.1 * exp( -away * away ) + 0.012 * exp( -0.0025 * away * away ) ) / sqrt( flat_ );
            }
        }

        if ( !hit.glass ) {
            if ( hit.away < FAR ) {
                // The floor: a little light from above, what the laser gives, and the spot where it ends.
                vec3 at = from + way * hit.away;
                float lit = 0.050 * exp( -0.05 * dot( at.xz, at.xz ) );

                for ( int k = 0; k < parts; ++k ) {
                    vec3 beam = ends[k] - starts[k];
                    float onBeam = clamp( dot( at - starts[k], beam ) / max( dot( beam, beam ), 1e-6 ), 0.0, 1.0 );
                    vec3 toBeam = starts[k] + beam * onBeam - at;
                    lit += 0.008 * toBeam.y / max( dot( toBeam, toBeam ), 0.01 );
                }

                if ( landed ) {
                    float spot = length( at - ends[parts - 1] ) / ( 2.2 * BEAM );
                    lit += 2.6 * exp( -spot * spot );
                }

                light += share * lit;
            }
            else {
                light += share * 0.020;
            }

            break;
        }

        // Edges of the glass catch a lamp high above.
        from += way * hit.away;
        way = bendWay( way, hit, glass );
        light += share * 0.10 * smoothstep( 0.93, 0.99, dot( way, normalize( vec3( -0.3, 1.0, 0.5 ) ) ) );
        share *= 0.96;
    }

    fragColor = addPicture( fragCoord, getTint( color ) * light * 1.05 );
}
