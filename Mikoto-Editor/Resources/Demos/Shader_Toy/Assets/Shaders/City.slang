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

// A city at night, seen from above. No list of houses: each one's height and its windows come from where it stands. Drag to
// look around.

#include "ShaderToy.slang"

static const int STEPS = 180;
static const float FAR = 60.0;

float getChance( vec2 cell ) {
    return fract( sin( dot( cell, vec2( 127.1, 311.7 ) ) ) * 43758.5453 );
}

// The nearest house: how far, and its height.
vec2 findHouse( vec3 p ) {
    vec2 cell = floor( p.xz );
    vec2 within = fract( p.xz ) - 0.5;
    float chance = getChance( cell );
    float middle = exp( -0.0016 * dot( cell - vec2( 0.0, floor( iTime * 0.7 ) ), cell - vec2( 0.0, floor( iTime * 0.7 ) ) ) );
    float height = 0.35 + 1.1 * chance + 3.6 * pow( getChance( cell + 9.0 ), 5.0 );
    float wide = 0.30 + 0.07 * getChance( cell + 3.0 );

    vec3 away = abs( vec3( within.x, p.y - 0.5 * height, within.y ) ) - vec3( wide, 0.5 * height, wide );
    float house = length( max( away, 0.0 ) ) + min( max( away.x, max( away.y, away.z ) ), 0.0 );

    // No farther than to the next cell, where another house may stand.
    float border = 0.5 - max( abs( within.x ), abs( within.y ) ) + 0.13;
    return vec2( min( house, border ), height );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    vec3 eye = vec3( 0.0, 4.6, iTime * 0.7 );
    vec2 look = vec2( 0.45 * sin( iTime * 0.07 ), -0.36 ) + vec2( 3.0, 1.0 ) * iDrag;
    look.y = clamp( look.y, -1.3, 0.15 );

    vec3 direction = normalize( vec3( p, 1.5 ) );
    direction.yz = mat2( cos( look.y ), -sin( look.y ), sin( look.y ), cos( look.y ) ) * direction.yz;
    direction.xz = mat2( cos( look.x ), sin( look.x ), -sin( look.x ), cos( look.x ) ) * direction.xz;

    vec3 haze = mix( vec3( 0.30, 0.15, 0.20 ), vec3( 0.020, 0.025, 0.070 ), smoothstep( -0.05, 0.35, direction.y ) );
    vec3 color = haze;

    vec2 star = floor( direction.xy / max( direction.z, 0.2 ) * 130.0 );
    color += step( 0.994, getChance( star ) ) * smoothstep( 0.1, 0.4, direction.y ) * 0.7;

    float way = 0.1;
    float ground = direction.y < 0.0 ? eye.y / -direction.y : FAR;
    vec2 house = vec2( 1.0, 0.0 );
    bool hit = false;

    for ( int i = 0; i < STEPS && way < min( ground, FAR ); ++i ) {
        house = findHouse( eye + direction * way );

        if ( house.x < 0.0012 * way ) {
            hit = true;
            break;
        }

        way += house.x;
    }

    // A ray along a street can run out of steps before it meets anything.
    way = hit || way >= ground ? min( way, ground ) : FAR;

    if ( way < FAR ) {
        vec3 at = eye + direction * way;
        vec2 cell = floor( at.xz );
        vec2 within = fract( at.xz ) - 0.5;
        vec3 seen = vec3( 0.0 );

        if ( way >= ground ) {
            // Streets, with lamps and cars.
            vec2 edge = abs( within );
            seen = vec3( 0.030, 0.026, 0.032 ) + vec3( 1.0, 0.55, 0.20 ) * 0.42 * exp( -14.0 * ( 0.5 - max( edge.x, edge.y ) ) );
            float lane = within.x > 0.0 ? 1.0 : -1.0;
            float car = smoothstep( 0.90, 1.0, fract( at.z * 0.45 + lane * iTime * 0.55 + getChance( vec2( floor( at.x + 0.5 ), lane ) ) ) );
            float road = smoothstep( 0.035, 0.0, abs( 0.5 - edge.x - 0.045 ) );
            seen += car * road * ( lane > 0.0 ? vec3( 2.6, 0.25, 0.12 ) : vec3( 2.2, 2.1, 1.7 ) );
        }
        else if ( at.y > house.y - 0.012 ) {
            // Roofs, some with a red light.
            float red = step( 0.72, getChance( cell + 21.0 ) ) * ( 0.5 + 0.5 * sin( iTime * 2.5 + 6.28 * getChance( cell ) ) );
            seen = vec3( 0.035, 0.035, 0.050 ) + vec3( 2.5, 0.12, 0.08 ) * red * exp( -260.0 * dot( within, within ) );
        }
        else {
            // Walls: the side that is not the nearest to an edge runs along.
            bool faces = abs( within.x ) > abs( within.y );
            float along = faces ? within.y : within.x;
            vec2 window = vec2( along * 15.0, at.y * 11.0 );
            vec2 id = floor( window );
            vec2 pane = abs( fract( window ) - 0.5 );
            float hole = smoothstep( 0.38, 0.30, pane.x ) * smoothstep( 0.34, 0.26, pane.y );
            float chance = getChance( id + cell * 17.0 + ( faces ? 5.0 : 0.0 ) );
            float lit = step( 0.62, chance + 0.07 * sin( iTime * 0.3 + chance * 80.0 ) );
            vec3 lamp = mix( vec3( 1.0, 0.62, 0.26 ), vec3( 0.55, 0.75, 1.0 ), step( 0.78, getChance( cell + 2.0 ) ) );

            // Far away the panes are smaller than a pixel, so only their average is left.
            float fine = smoothstep( 34.0, 9.0, way );
            seen = vec3( 0.022, 0.024, 0.040 ) + vec3( 1.0, 0.5, 0.2 ) * 0.10 * exp( -3.5 * at.y );
            seen += lamp * mix( 0.17, hole * lit * ( 0.45 + 0.9 * getChance( id + 3.0 ) ), fine );
        }

        color = mix( haze, seen, exp( -0.0013 * way * way ) );
    }

    fragColor = vec4( pow( color / ( 1.0 + 0.2 * color ), vec3( 0.55 ) ), 1.0 );
}
