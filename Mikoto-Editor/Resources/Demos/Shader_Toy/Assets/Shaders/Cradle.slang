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

// Newton's cradle, ray traced: the balls mirror each other, and the mirrors in them mirror the rest. Drag to go around it.

#include "ShaderToy.slang"

static const int BALLS = 5;
static const int BOUNCES = 7;
static const float RADIUS = 0.30;
static const float TALL = 2.15;
static const float FAR = 1e4;

// Only the balls at the ends move, one after the other.
vec3 getBall( int index ) {
    float swing = 0.72 * cos( iTime * 2.35 );
    float angle = index == 0 ? min( swing, 0.0 ) : ( index == BALLS - 1 ? max( swing, 0.0 ) : 0.0 );
    float length_ = TALL - RADIUS - 0.12;
    return vec3( ( float( index ) - 2.0 ) * 2.0 * RADIUS + sin( angle ) * length_, TALL - cos( angle ) * length_, 0.0 );
}

float crossBall( vec3 from, vec3 way, vec3 middle, float radius ) {
    vec3 off = from - middle;
    float half = dot( off, way );
    float inside = half * half - dot( off, off ) + radius * radius;
    float away = -half - sqrt( max( inside, 0.0 ) );
    return inside > 0.0 && away > 0.001 ? away : FAR;
}

// A round stick from a to b. The normal is straight away from its middle.
float crossStick( vec3 from, vec3 way, vec3 a, vec3 b, float radius, out vec3 normal ) {
    vec3 along = b - a;
    vec3 off = from - a;
    float aa = dot( along, along );
    float aw = dot( along, way );
    float ao = dot( along, off );
    float x = aa - aw * aw;
    float y = aa * dot( off, way ) - ao * aw;
    float z = aa * ( dot( off, off ) - radius * radius ) - ao * ao;
    float inside = y * y - x * z;
    normal = vec3( 0.0, 1.0, 0.0 );

    if ( inside < 0.0 ) {
        return FAR;
    }

    float away = ( -y - sqrt( inside ) ) / x;
    float place = ao + away * aw;

    if ( away < 0.001 || place < 0.0 || place > aa ) {
        return FAR;
    }

    normal = ( off + way * away - along * place / aa ) / radius;
    return away;
}

// A studio: one large soft lamp above, one at the side, and a warm wall.
vec3 getStudio( vec3 way ) {
    vec3 color = mix( vec3( 0.16, 0.11, 0.09 ), vec3( 0.035, 0.045, 0.075 ), smoothstep( -0.1, 0.7, way.y ) );
    vec2 top = way.xz / max( way.y, 0.05 );
    color += vec3( 1.0, 0.95, 0.88 ) * 2.6 * smoothstep( 1.0, 0.85, abs( top.x ) ) * smoothstep( 0.55, 0.42, abs( top.y + 0.3 ) ) * step( 0.05, way.y );
    vec2 side = way.yz / max( -way.x, 0.05 );
    color += vec3( 0.55, 0.75, 1.0 ) * 1.5 * smoothstep( 0.55, 0.45, abs( side.x - 0.45 ) ) * smoothstep( 0.45, 0.35, abs( side.y + 0.3 ) ) * step( 0.05, -way.x );
    return color + vec3( 1.0, 0.50, 0.22 ) * 0.45 * exp( -6.0 * ( way.y - 0.06 ) * ( way.y - 0.06 ) ) * smoothstep( -0.2, 1.0, way.x );
}

// How much of the lamp above a ball hides from a place: softer the farther away it is.
float getShade( vec3 at ) {
    float light = 1.0;
    vec3 toLamp = normalize( vec3( 0.05, 1.0, -0.28 ) );

    for ( int i = 0; i < BALLS; ++i ) {
        vec3 off = getBall( i ) - at;
        float along = dot( off, toLamp );
        float away = length( off - toLamp * along );
        light *= 1.0 - 0.80 * smoothstep( RADIUS + 0.34 * along, RADIUS - 0.30 * along, away ) * step( 0.0, along );
    }

    return light;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec3 color = vec3( 0.0 );

    float angle = 0.50 + 0.15 * sin( iTime * 0.11 ) + 4.0 * iDrag.x;
    float height = clamp( 0.17 + 1.2 * iDrag.y, 0.02, 1.3 );
    vec3 target = vec3( 0.0, 0.98, 0.0 );
    vec3 eye = target + 6.4 * vec3( sin( angle ) * cos( height ), sin( height ), -cos( angle ) * cos( height ) );
    vec3 forward = normalize( target - eye );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );

    // Four rays in every pixel, for smooth edges.
    for ( int sample_ = 0; sample_ < 4; ++sample_ ) {
        vec2 shift = vec2( mod( float( sample_ ), 2.0 ), floor( float( sample_ ) * 0.5 ) ) * 0.5 - 0.25;
        vec2 p = ( 2.0 * ( fragCoord + shift ) - iResolution.xy ) / iResolution.y;
        vec3 from = eye;
        vec3 way = normalize( p.x * right + p.y * cross( forward, right ) + 2.6 * forward );
        vec3 share = vec3( 1.0 );

        for ( int i = 0; i < BOUNCES; ++i ) {
            float away = way.y < 0.0 ? -from.y / way.y : FAR;
            vec3 normal = vec3( 0.0, 1.0, 0.0 );
            int what = 0;

            for ( int k = 0; k < BALLS; ++k ) {
                vec3 middle = getBall( k );
                float ball = crossBall( from, way, middle, RADIUS );

                if ( ball < away ) {
                    away = ball;
                    normal = ( from + way * ball - middle ) / RADIUS;
                    what = 1;
                }

                // Two strings for each, so that it can only swing one way.
                for ( int side = -1; side <= 1; side += 2 ) {
                    vec3 turned;
                    vec3 top = vec3( ( float( k ) - 2.0 ) * 2.0 * RADIUS, TALL, 0.62 * float( side ) );
                    float string = crossStick( from, way, middle + vec3( 0.0, RADIUS * 0.96, 0.0 ), top, 0.006, turned );

                    if ( string < away ) {
                        away = string;
                        normal = turned;
                        what = 2;
                    }
                }
            }

            for ( int side = -1; side <= 1; side += 2 ) {
                float z = 0.62 * float( side );
                vec3 turned;
                vec3 a = vec3( -1.75, TALL, z );
                vec3 b = vec3( 1.75, TALL, z );
                float stick = crossStick( from, way, a, b, 0.035, turned );

                if ( stick < away ) {
                    away = stick;
                    normal = turned;
                    what = 3;
                }

                for ( int end = -1; end <= 1; end += 2 ) {
                    vec3 top = vec3( 1.75 * float( end ), TALL, z );
                    stick = crossStick( from, way, vec3( top.x, 0.0, z ), top, 0.035, turned );

                    if ( stick < away ) {
                        away = stick;
                        normal = turned;
                        what = 3;
                    }

                    float joint = crossBall( from, way, top, 0.05 );

                    if ( joint < away ) {
                        away = joint;
                        normal = ( from + way * joint - top ) / 0.05;
                        what = 3;
                    }
                }
            }

            if ( away >= FAR ) {
                color += share * getStudio( way );
                break;
            }

            from += way * away;

            if ( what == 2 ) {
                color += share * vec3( 0.20, 0.19, 0.18 );
                break;
            }

            if ( what == 3 ) {
                // The frame is painted black, and only shines where the lamp is.
                vec3 back = reflect( way, normal );
                color += share * ( vec3( 0.035, 0.034, 0.036 ) * ( 0.6 + 0.6 * normal.y ) + 0.55 * pow( max( dot( back, normalize( vec3( 0.0, 1.0, -0.3 ) ) ), 0.0 ), 9.0 ) );
                break;
            }

            float facing = max( -dot( way, normal ), 0.0 );

            if ( what == 0 ) {
                // A polished table, which the dark swallows far away.
                float far = exp( -0.035 * dot( from.xz, from.xz ) );
                float board = floor( from.z * 1.6 );
                float grain = 0.5 + 0.5 * sin( ( from.z + 0.05 * sin( from.x * 0.9 + board * 4.0 ) ) * 75.0 + 1.5 * sin( from.x * 2.3 + board * 7.0 ) );
                float gap = smoothstep( 0.0, 0.03, min( fract( from.z * 1.6 ), 1.0 - fract( from.z * 1.6 ) ) );
                vec3 wood = mix( vec3( 0.17, 0.070, 0.030 ), vec3( 0.21, 0.092, 0.040 ), grain ) * ( 0.85 + 0.15 * sin( board * 5.0 ) ) * ( 0.45 + 0.55 * gap );
                color += share * mix( getStudio( normalize( vec3( way.x, 0.0, way.z ) ) ), wood * ( 0.10 + 1.15 * getShade( from ) ), far );
                share *= ( 0.04 + 0.75 * pow( 1.0 - facing, 5.0 ) ) * far;
            }
            else {
                share *= mix( vec3( 0.86, 0.87, 0.90 ), vec3( 1.0 ), pow( 1.0 - facing, 5.0 ) );
            }

            way = reflect( way, normal );
            from += normal * 0.0012;

            if ( share.g < 0.01 ) {
                break;
            }
        }
    }

    color *= 0.25;
    color = color * ( 2.51 * color + 0.03 ) / ( color * ( 2.43 * color + 0.59 ) + 0.14 );
    fragColor = vec4( pow( clamp( color, 0.0, 1.0 ), vec3( 0.4545 ) ), 1.0 );
}
