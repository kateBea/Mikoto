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

// Path tracing without triangles or balls: each ray walks as far as the nearest stone is away, and does that again after
// every bounce.

#include "ShaderToyBuffer.slang"

static const float MOST = 1800.0;
static const float FAR = 24.0;
static const int STEPS = 110;
static const int BOUNCES = 4;
static const int FOLDS = 7;

static vec3 sunWay = normalize( vec3( -0.62, 0.42, -0.50 ) );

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

// x: how far. y: how close the folds came to a corner, for the color.
vec2 findAway( vec3 p ) {
    vec3 q = p;
    float scale = 1.0;
    float corner = 10.0;

    for ( int i = 0; i < FOLDS; ++i ) {
        // The same corner for all sides, a little turned, and larger.
        q = abs( q );
        q = q.x < q.y ? q.yxz : q;
        q = q.x < q.z ? q.zyx : q;
        q = q.y < q.z ? q.xzy : q;
        q.xy = mat2( 0.9962, 0.0872, -0.0872, 0.9962 ) * q.xy;
        q.yz = mat2( 0.9890, -0.1478, 0.1478, 0.9890 ) * q.yz;
        q = q * 2.55 - vec3( 1.55, 1.55, 0.62 );
        q.z = q.z < -0.62 ? q.z + 1.24 : q.z;
        scale *= 2.55;
        corner = min( corner, length( q.xy ) );
    }

    vec3 away = abs( q ) - vec3( 1.0, 1.0, 0.9 );
    float stone = ( length( max( away, 0.0 ) ) + min( max( away.x, max( away.y, away.z ) ), 0.0 ) ) / scale;
    return vec2( min( stone, p.y + 1.02 ), p.y + 1.02 < stone ? 10.0 : corner );
}

vec3 getNormal( vec3 p ) {
    vec2 e = vec2( 0.0007, 0.0 );
    return normalize( vec3(
        findAway( p + e.xyy ).x - findAway( p - e.xyy ).x,
        findAway( p + e.yxy ).x - findAway( p - e.yxy ).x,
        findAway( p + e.yyx ).x - findAway( p - e.yyx ).x ) + 1e-7 );
}

// How far a ray gets, or FAR.
float march( vec3 from, vec3 way ) {
    float walked = 0.0;

    for ( int i = 0; i < STEPS && walked < FAR; ++i ) {
        float away = findAway( from + way * walked ).x;

        if ( away < 0.0005 * max( walked, 0.6 ) ) {
            return walked;
        }

        walked += away;
    }

    return FAR;
}

vec3 getSky( vec3 way ) {
    vec3 sky = mix( vec3( 1.0, 0.58, 0.34 ), vec3( 0.16, 0.28, 0.58 ), smoothstep( -0.05, 0.65, way.y ) ) * 0.75;
    return sky + vec3( 1.0, 0.50, 0.20 ) * 1.5 * pow( max( dot( way, sunWay ), 0.0 ), 14.0 );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    startRandom( fragCoord );

    float angle = 2.55 + 4.0 * iDrag.x;
    float height = clamp( 0.20 + 1.3 * iDrag.y, -0.12, 1.3 );
    vec3 target = vec3( 0.0, -0.12, 0.0 );
    vec3 eye = target + 3.9 * vec3( sin( angle ) * cos( height ), sin( height ), -cos( angle ) * cos( height ) );
    vec3 forward = normalize( target - eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );
    vec2 p = ( 2.0 * ( fragCoord + vec2( getRandom(), getRandom() ) - 0.5 ) - iResolution.xy ) / iResolution.y;

    vec3 from = eye;
    vec3 way = normalize( p.x * right + p.y * cross( forward, right ) + 2.5 * forward );
    vec3 light = vec3( 0.0 );
    vec3 share = vec3( 1.0 );

    for ( int i = 0; i < BOUNCES; ++i ) {
        float away = march( from, way );

        if ( away >= FAR ) {
            light += share * getSky( way );
            break;
        }

        from += way * away;
        vec3 normal = getNormal( from );
        float corner = findAway( from ).y;
        bool floor_ = corner > 9.0;

        vec3 stone = mix( vec3( 0.86, 0.62, 0.42 ), vec3( 0.42, 0.44, 0.46 ), smoothstep( 0.15, 1.1, corner ) );
        stone = floor_ ? vec3( 0.44, 0.36, 0.30 ) : stone;

        // Deep inside, something burns.
        float deep = floor_ ? 0.0 : smoothstep( 0.62, 0.40, length( from ) );
        light += share * vec3( 9.0, 2.6, 0.5 ) * deep;

        share *= stone;
        from += normal * 0.0016;

        vec3 sun = normalize( sunWay + 0.02 * scatter( sunWay ) );
        float facing = dot( sun, normal );

        if ( facing > 0.0 && march( from, sun ) >= FAR ) {
            light += share * vec3( 3.6, 2.35, 1.25 ) * facing;
        }

        way = scatter( normal );
    }

    fragColor = addPicture( fragCoord, min( light, vec3( 12.0 ) ) );
}
