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

// A box of mirrors, with light along its edges. Every ray is thrown back up to thirty times, so the room seems to have no end.
// Drag to look around.

#include "ShaderToy.slang"

static const int BOUNCES = 30;
static const vec3 ROOM = vec3( 1.7, 1.1, 1.7 );

vec3 getNeon( float which ) {
    return 0.5 + 0.5 * cos( which * 2.1 + iTime * 0.35 + vec3( 0.0, 2.1, 4.2 ) );
}

float crossBall( vec3 from, vec3 way, vec3 middle, float radius ) {
    vec3 off = from - middle;
    float half = dot( off, way );
    float inside = half * half - dot( off, off ) + radius * radius;
    float away = -half - sqrt( max( inside, 0.0 ) );
    return inside > 0.0 && away > 0.001 ? away : 1e4;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    float angle = 0.55 + 0.07 * iTime + 4.0 * iDrag.x;
    float height = clamp( 0.18 + 1.2 * iDrag.y, -0.6, 0.6 );
    vec3 from = 1.35 * vec3( sin( angle ) * cos( height ), 0.75 * sin( height ), -cos( angle ) * cos( height ) );
    vec3 forward = normalize( -from );
    vec3 right = normalize( cross( vec3( 0.0, 1.0, 0.0 ), forward ) );
    vec3 way = normalize( p.x * right + p.y * cross( forward, right ) + 1.15 * forward );

    vec3 color = vec3( 0.0 );
    vec3 share = vec3( 1.0 );
    float walked = 0.0;

    for ( int i = 0; i < BOUNCES; ++i ) {
        vec3 wall = ( sign( way ) * ROOM - from ) / way;
        float away = min( wall.x, min( wall.y, wall.z ) );
        vec3 normal = away == wall.x ? vec3( -sign( way.x ), 0.0, 0.0 ) : ( away == wall.y ? vec3( 0.0, -sign( way.y ), 0.0 ) : vec3( 0.0, 0.0, -sign( way.z ) ) );

        // A ball of chrome in the middle, and small lamps around it.
        float ball = crossBall( from, way, vec3( 0.0, 0.10 * sin( iTime * 0.8 ), 0.0 ), 0.42 );
        bool chrome = ball < away;
        away = min( away, ball );
        bool ends = false;

        for ( int k = 0; k < 3; ++k ) {
            float turn = iTime * 0.9 + 2.094 * float( k );
            vec3 middle = vec3( 0.78 * cos( turn ), 0.32 * sin( turn * 1.3 ), 0.78 * sin( turn ) );
            float lamp = crossBall( from, way, middle, 0.065 );
            vec3 tint = getNeon( float( k ) + 5.0 );

            if ( lamp < away ) {
                away = lamp;
                color += share * tint * 2.6;
                ends = true;
            }

            // Its shine in the air.
            float along = clamp( dot( middle - from, way ), 0.0, away );
            float off = length( from + way * along - middle );
            color += share * tint * 0.0035 / ( off * off + 0.01 ) * ( lamp > away ? 1.0 : 0.3 );
        }

        if ( ends ) {
            break;
        }

        walked += away;
        from += way * away;
        share *= exp( -0.035 * away );

        if ( chrome ) {
            normal = normalize( from - vec3( 0.0, 0.10 * sin( iTime * 0.8 ), 0.0 ) );
            share *= vec3( 0.80, 0.82, 0.86 );
        }
        else {
            // How far the three edges of this wall are.
            vec3 left = ROOM - abs( from );
            float which = normal.x != 0.0 ? ( left.y < left.z ? 0.0 : 1.0 ) : ( normal.y != 0.0 ? ( left.x < left.z ? 2.0 : 0.0 ) : ( left.x < left.y ? 1.0 : 2.0 ) );
            float edge = normal.x != 0.0 ? min( left.y, left.z ) : ( normal.y != 0.0 ? min( left.x, left.z ) : min( left.x, left.y ) );

            // Farther away the tube is thinner than a pixel.
            float soft = 0.002 + 0.0022 * walked;
            vec3 tint = getNeon( which );
            color += share * tint * ( 2.6 * smoothstep( 0.014 + soft, 0.014 - soft, edge ) * 0.014 / ( 0.014 + 0.35 * soft ) + 0.006 / ( edge + 0.05 ) );
            share *= vec3( 0.74, 0.79, 0.77 );
        }

        way = reflect( way, normal );
        from += normal * 0.0005;

        if ( share.g < 0.01 ) {
            break;
        }
    }

    color = color * ( 2.51 * color + 0.03 ) / ( color * ( 2.43 * color + 0.59 ) + 0.14 );
    fragColor = vec4( pow( clamp( color, 0.0, 1.0 ), vec3( 0.4545 ) ), 1.0 );
}
