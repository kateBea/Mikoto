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

// A window on a rainy night. Every drop is a small lens, which shows the street behind the glass upside down.

#include "ShaderToy.slang"

float getChance( vec2 cell ) {
    return fract( sin( dot( cell, vec2( 127.1, 311.7 ) ) ) * 43758.5453 );
}

// The street: lamps, far out of focus.
vec3 getStreet( vec2 p, float blur ) {
    vec3 color = mix( vec3( 0.050, 0.035, 0.060 ), vec3( 0.015, 0.025, 0.060 ), smoothstep( -0.8, 0.9, p.y ) );

    for ( int i = 0; i < 26; ++i ) {
        float n = float( i );
        float speed = getChance( vec2( n, 1.0 ) ) < 0.45 ? 0.10 * ( getChance( vec2( n, 2.0 ) ) - 0.5 ) : 0.0;
        float wide = 2.3;
        vec2 at = vec2( mod( getChance( vec2( n, 3.0 ) ) * 2.0 * wide + iTime * speed, 2.0 * wide ) - wide, -0.50 + 1.05 * pow( getChance( vec2( n, 4.0 ) ), 1.6 ) );
        float size = ( 0.07 + 0.10 * getChance( vec2( n, 5.0 ) ) ) * ( 0.25 + 0.75 * blur );
        vec3 tint = 0.55 + 0.45 * cos( 6.2831 * getChance( vec2( n, 6.0 ) ) + vec3( 0.0, 1.5, 3.2 ) );
        tint = mix( tint, vec3( 1.0, 0.62, 0.25 ), 0.55 );
        float away = length( p - at );
        color += tint * ( ( 0.62 + 1.3 * ( 1.0 - blur ) ) * smoothstep( size, size * ( 1.0 - 0.35 * blur ) - 0.006, away ) * ( 0.75 + 0.35 * smoothstep( 0.5 * size, size, away ) ) );
    }

    return color;
}

// Drops that run down, one in each tall cell. xy: how the glass bends here, from -1 to 1. z: how wet it is.
vec3 getRunning( vec2 p, float scale, float seed ) {
    vec2 size = vec2( 0.5, 2.2 ) / scale;
    float column = floor( p.x / size.x );
    float y = p.y + iTime * ( 0.05 + 0.05 * getChance( vec2( column, seed ) ) ) + 9.0 * getChance( vec2( column, seed + 1.0 ) );
    vec2 cell = vec2( column, floor( y / size.y ) );
    vec2 f = vec2( p.x - ( column + 0.5 ) * size.x, y - cell.y * size.y );

    float chance = getChance( cell + seed );
    float there = step( 0.25, chance );
    float sway = size.x * ( 0.45 * ( chance - 0.5 ) + 0.07 * sin( p.y * 15.0 + chance * 30.0 ) );

    // It waits, lets go, and waits again.
    float time = iTime * 0.22 + chance * 6.0;
    float at = size.y * ( 0.80 - 0.62 * fract( time - 0.13 * sin( 6.2831 * time ) ) );
    float radius = 0.085 / scale * ( 0.7 + 0.6 * chance );

    // Round below, and drawn out above.
    vec2 away = ( f - vec2( sway, at ) ) / radius;
    away.y *= away.y > 0.0 ? 0.62 : 1.0;
    float drop = there * smoothstep( 1.0, 0.82, length( away ) );

    // Its way down stays clear for a while, with small drops in it.
    float above = clamp( ( f.y - at ) / ( size.y - at ), 0.0, 1.0 );
    float trail = there * step( at, f.y ) * smoothstep( radius * 0.75, radius * 0.45, abs( f.x - sway ) ) * ( 1.0 - above );
    float part = radius * 2.1;
    vec2 bead = vec2( f.x - sway - 0.25 * radius * sin( floor( f.y / part ) * 7.0 ), ( fract( f.y / part ) - 0.5 ) * part ) / ( radius * 0.42 );
    float beads = there * step( at + radius, f.y ) * smoothstep( 1.0, 0.7, length( bead ) ) * step( 0.25, 1.0 - above );

    return vec3( drop > 0.0 ? away : bead * step( 0.01, beads ), max( drop, max( beads, 0.75 * trail ) ) );
}

// Drops that stay, and dry up.
vec3 getResting( vec2 p, float scale ) {
    vec2 q = p * scale;
    vec2 cell = floor( q );
    float chance = getChance( cell );
    float fades = 1.0 - fract( iTime * 0.05 + chance * 7.0 );
    float radius = 0.10 + 0.17 * fract( chance * 13.0 ) * smoothstep( 0.0, 0.5, fades );
    vec2 away = ( fract( q ) - 0.5 - 0.20 * vec2( sin( chance * 60.0 ), cos( chance * 91.0 ) ) ) / radius;
    float drop = smoothstep( 1.0, 0.75, length( away ) ) * step( 0.40, chance );
    return vec3( away * step( 0.01, drop ), drop );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;

    vec3 wet = getResting( p + 3.0, 17.0 );
    vec3 next = getResting( p, 8.0 );
    wet = next.z > 0.01 ? next : wet;
    next = getRunning( p + 7.0, 1.7, 11.0 );
    wet = next.z > 0.01 ? next : wet;
    next = getRunning( p, 1.0, 3.0 );
    wet = next.z > 0.01 ? next : wet;
    float clear = wet.z;
    vec2 bend = wet.xy;

    // The mouse wipes the mist away.
    if ( iMouse.z > 0.0 ) {
        vec2 hand = p - ( 2.0 * iMouse.xy - iResolution.xy ) / iResolution.y;
        clear = max( clear, smoothstep( 0.28, 0.16, length( hand ) ) );
    }

    vec3 misty = getStreet( p, 1.0 ) * 0.85 + vec3( 0.045, 0.050, 0.070 );

    // A drop shows a good part of the street, upside down.
    float steep = dot( bend, bend );
    vec3 sharp = getStreet( p - bend * ( 0.45 + 0.55 * steep ) * vec2( 0.9, 0.55 ), 0.30 ) * 1.3;
    sharp += vec3( 0.050, 0.060, 0.095 ) * ( 1.0 - 0.6 * bend.y );
    sharp *= 1.0 - 0.45 * smoothstep( 0.55, 1.0, steep );
    vec3 color = mix( misty, sharp, clear );

    // The lamps above are mirrored at the upper edge of a drop.
    vec2 shine = bend - vec2( -0.30, 0.48 );
    color += vec3( 0.80, 0.88, 1.0 ) * 0.55 * smoothstep( 0.22, 0.05, length( shine ) ) * step( 0.01, clear ) * step( 0.01, steep );
    color += vec3( 1.0, 0.65, 0.35 ) * 0.22 * smoothstep( 0.45, 0.95, -bend.y ) * clear;
    color *= 1.0 - 0.16 * dot( p * vec2( 0.5, 0.8 ), p * vec2( 0.5, 0.8 ) );
    fragColor = vec4( pow( color, vec3( 0.72 ) ), 1.0 );
}
