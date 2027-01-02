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

// Flames: noise that rises, thinner and redder the higher it gets. Hold the mouse to blow.

#include "ShaderToy.slang"

float getChance( vec2 cell ) {
    return fract( sin( dot( cell, vec2( 127.1, 311.7 ) ) ) * 43758.5453 );
}

float getNoise( vec2 p ) {
    vec2 cell = floor( p );
    vec2 f = fract( p );
    f = f * f * ( 3.0 - 2.0 * f );
    return mix( mix( getChance( cell ), getChance( cell + vec2( 1.0, 0.0 ) ), f.x ), mix( getChance( cell + vec2( 0.0, 1.0 ) ), getChance( cell + vec2( 1.0, 1.0 ) ), f.x ), f.y );
}

float getLayers( vec2 p ) {
    float sum = 0.0;
    float share = 0.5;

    for ( int i = 0; i < 5; ++i ) {
        sum += share * getNoise( p );
        p = mat2( 1.6, 1.2, -1.2, 1.6 ) * p + 3.7;
        share *= 0.5;
    }

    return sum;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = fragCoord / iResolution.y;
    float middle = 0.5 * iResolution.x / iResolution.y;
    vec2 q = vec2( p.x - middle, p.y );

    // Away from the mouse.
    if ( iMouse.z > 0.0 ) {
        vec2 away = p - iMouse.xy / iResolution.y;
        q.x -= 0.16 * sign( away.x ) * exp( -24.0 * dot( away, away ) );
        q.y += 0.10 * exp( -24.0 * dot( away, away ) );
    }

    // The flames lick around each other: noise that is moved by noise.
    vec2 rise = vec2( 0.0, iTime * 0.9 );
    float sway = getLayers( q * 3.0 - rise * 0.8 ) - 0.5;
    float shape = getLayers( vec2( q.x * 5.0 + 1.6 * sway, q.y * 2.6 ) - rise * 2.2 );

    float width = 0.62 - 0.42 * q.y;
    float body = 1.0 - smoothstep( 0.1, 1.0, abs( q.x + 0.25 * sway * q.y ) / width );
    float heat = body * ( 1.25 - 1.15 * q.y ) * ( 0.35 + 1.35 * shape );
    heat = clamp( heat * heat * 1.5, 0.0, 1.6 );

    vec3 color = vec3( 1.5, 0.95, 0.55 ) * vec3( heat, heat * heat * 0.85, pow( heat, 4.0 ) * 0.5 );

    // Smoke, which the fire lights from below.
    float smoke = getLayers( vec2( q.x * 2.0 + sway, q.y * 1.6 ) - rise * 0.55 );
    color += vec3( 0.16, 0.10, 0.09 ) * smoke * smoothstep( 0.15, 0.9, q.y ) * smoothstep( 1.1, 0.2, abs( q.x ) );

    // Sparks: one in each cell of a grid that flies up.
    for ( int i = 0; i < 3; ++i ) {
        float layer = float( i );
        vec2 grid = ( q + vec2( 0.05 * sin( q.y * 7.0 + iTime * 2.0 + layer ), 0.0 ) ) * ( 9.0 + 4.0 * layer ) - vec2( 0.0, iTime * ( 4.2 + 1.3 * layer ) );
        vec2 cell = floor( grid );
        vec2 place = 0.2 + 0.6 * vec2( getChance( cell + layer ), getChance( cell + 31.0 + layer ) );
        float there = step( 0.86, getChance( cell + 77.0 * ( layer + 1.0 ) ) );
        float away = length( fract( grid ) - place );
        color += vec3( 1.0, 0.45, 0.12 ) * there * 0.0035 / ( away * away + 0.0025 ) * smoothstep( 0.95, 0.1, q.y ) * smoothstep( 0.75, 0.2, abs( q.x ) );
    }

    color += vec3( 0.35, 0.09, 0.02 ) * 0.55 * exp( -2.6 * length( q * vec2( 0.8, 1.2 ) ) );
    fragColor = vec4( pow( 1.0 - exp( -1.4 * color ), vec3( 0.75 ) ), 1.0 );
}
