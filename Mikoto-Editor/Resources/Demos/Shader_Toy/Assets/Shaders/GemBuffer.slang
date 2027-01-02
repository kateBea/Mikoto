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

// A stone is what is left between many planes. Light that gets in is thrown from facet to facet until it finds a way out.

#include "ShaderToyBuffer.slang"

static const float MOST = 1800.0;
static const float FAR = 100.0;
static const int BOUNCES = 16;
static const int SAMPLES = 2;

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

// Sides of a cut, all around: how steep they are, and how far from the middle.
struct Ring {
    int count;
    float shift;
    float steep;
    float away;
};

static const int RINGS = 6;

Ring getRing( int index ) {
    static const Ring CUT[RINGS] = {
        { 8, 0.0, 0.602, 0.720 },  // the large ones above
        { 8, 0.5, 0.385, 0.525 },  // around the table
        { 16, 0.5, 0.735, 0.828 }, // above the edge
        { 16, 0.5, 1.5708, 0.985 },// the edge
        { 8, 0.0, -0.711, 0.652 }, // the large ones below
        { 16, 0.5, -0.750, 0.684 } // below the edge
    };
    return CUT[index];
}

// One more plane that the ray goes through, inward or outward.
void cutPlane( vec3 from, vec3 way, vec3 normal, float away, inout vec2 hit, inout vec3 normalIn, inout vec3 normalOut ) {
    float speed = dot( normal, way );
    float left = away - dot( normal, from );

    if ( abs( speed ) < 1e-6 ) {
        hit = left < 0.0 ? vec2( FAR, -FAR ) : hit;
        return;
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

vec2 crossGem( vec3 from, vec3 way, out vec3 normalIn, out vec3 normalOut ) {
    vec2 hit = vec2( -FAR, FAR );
    normalIn = vec3( 0.0, 1.0, 0.0 );
    normalOut = vec3( 0.0, 1.0, 0.0 );

    // The table on top.
    cutPlane( from, way, vec3( 0.0, 1.0, 0.0 ), 0.33, hit, normalIn, normalOut );

    for ( int i = 0; i < RINGS; ++i ) {
        Ring ring = getRing( i );

        for ( int k = 0; k < ring.count; ++k ) {
            float angle = 6.2831 * ( float( k ) + ring.shift ) / float( ring.count );
            float side = sin( abs( ring.steep ) );
            vec3 normal = vec3( cos( angle ) * side, sign( ring.steep ) * cos( ring.steep ), sin( angle ) * side );
            cutPlane( from, way, normal, ring.away, hit, normalIn, normalOut );
        }
    }

    return hit;
}

// A dark studio with soft lamps, whose edges make the facets sparkle.
float getStudio( vec3 way, float color ) {
    float light = 0.018 + 0.05 * max( way.y, 0.0 );
    light += 6.0 * smoothstep( 0.90, 0.93, dot( way, normalize( vec3( 0.55, 0.80, -0.30 ) ) ) );
    light += 3.6 * smoothstep( 0.90, 0.93, dot( way, normalize( vec3( -0.85, 0.42, -0.35 ) ) ) );
    light += 26.0 * smoothstep( 0.9925, 0.9950, dot( way, normalize( vec3( -0.20, 0.95, 0.35 ) ) ) );
    light += 20.0 * smoothstep( 0.9940, 0.9960, dot( way, normalize( vec3( 0.35, 0.55, 0.80 ) ) ) );

    // Strips of lamps along the ceiling, and a cool wall behind.
    light += 1.5 * smoothstep( 0.30, 0.45, way.y ) * smoothstep( 0.70, 0.90, sin( 7.0 * atan( way.z, way.x ) ) );
    return light + 0.35 * smoothstep( 0.2, 1.0, way.z ) * smoothstep( 0.55, 0.42, color );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    startRandom( fragCoord );
    vec3 sum = vec3( 0.0 );

    float angle = 0.35 + 4.0 * iDrag.x;
    float height = clamp( 0.78 + 1.6 * iDrag.y, -1.3, 1.45 );
    vec3 target = vec3( 0.0, -0.17, 0.0 );
    vec3 eye = target + 5.4 * vec3( sin( angle ) * cos( height ), sin( height ), -cos( angle ) * cos( height ) );
    vec3 forward = normalize( target - eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );

    for ( int i = 0; i < SAMPLES; ++i ) {
        float color = mix( 0.40, 0.68, getRandom() );
        float stone = 2.38 + 0.0135 / ( color * color );
        vec2 p = ( 2.0 * ( fragCoord + vec2( getRandom(), getRandom() ) - 0.5 ) - iResolution.xy ) / iResolution.y;
        vec3 way = normalize( p.x * right + p.y * cross( forward, right ) + 4.6 * forward );
        vec3 from = eye;
        vec3 normalIn;
        vec3 normalOut;
        vec2 hit = crossGem( from, way, normalIn, normalOut );
        float light = 0.0;

        if ( hit.x < hit.y && hit.x > 0.0 ) {
            float share = 1.0;
            float side = -dot( way, normalIn );
            float mirror = getMirror( side, 1.0 / stone );
            from += way * hit.x;

            if ( getRandom() < mirror ) {
                light = getStudio( reflect( way, normalIn ), color );
            }
            else {
                float ratio = 1.0 / stone;
                way = normalize( ratio * way + ( ratio * side - sqrt( max( 1.0 - ratio * ratio * ( 1.0 - side * side ), 0.0 ) ) ) * normalIn );

                // Around inside.
                for ( int k = 0; k < BOUNCES; ++k ) {
                    hit = crossGem( from - way * 0.0001, way, normalIn, normalOut );
                    from += way * max( hit.y - 0.0001, 0.0 );
                    side = dot( way, normalOut );

                    if ( getRandom() >= getMirror( side, stone ) ) {
                        way = normalize( stone * way - ( stone * side - sqrt( max( 1.0 - stone * stone * ( 1.0 - side * side ), 0.0 ) ) ) * normalOut );
                        light = share * getStudio( way, color );
                        break;
                    }

                    way = reflect( way, normalOut );
                    share *= 0.985;
                }
            }
        }
        else {
            // The room behind, out of focus.
            light = 0.030 + 0.085 * exp( -1.1 * dot( p - vec2( 0.0, 0.1 ), p - vec2( 0.0, 0.1 ) ) ) * ( color < 0.52 ? 1.35 : 0.85 );
        }

        sum += getTint( color ) * light;
    }

    fragColor = addPicture( fragCoord, sum / float( SAMPLES ) );
}
