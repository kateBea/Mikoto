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

// The ink of Ink.slang: its color, and nothing else. It is carried along by a current that turns here and there.

#include "ShaderToyBuffer.slang"

float getChance( vec2 cell ) {
    return fract( sin( dot( cell, vec2( 127.1, 311.7 ) ) ) * 43758.5453 );
}

float getNoise( vec2 p ) {
    vec2 cell = floor( p );
    vec2 f = fract( p );
    f = f * f * ( 3.0 - 2.0 * f );
    return mix( mix( getChance( cell ), getChance( cell + vec2( 1.0, 0.0 ) ), f.x ), mix( getChance( cell + vec2( 0.0, 1.0 ) ), getChance( cell + vec2( 1.0, 1.0 ) ), f.x ), f.y );
}

// Hills of noise. The current runs around them and never up or down, so that nothing piles up.
float getHills( vec2 p ) {
    return getNoise( p * 2.1 + vec2( 0.0, iTime * 0.09 ) ) + 0.5 * getNoise( p * 4.7 - vec2( iTime * 0.13, 0.0 ) ) + 0.22 * getNoise( p * 10.3 + iTime * 0.17 );
}

vec2 getCurrent( vec2 p ) {
    vec2 e = vec2( 0.01, 0.0 );
    return vec2( getHills( p + e.yx ) - getHills( p - e.yx ), getHills( p - e ) - getHills( p + e ) ) / ( 2.0 * e.x );
}

// How much of a round brush is here.
float getBrush( vec2 p, vec2 middle, float size ) {
    vec2 away = ( p - middle ) / size;
    return exp( -dot( away, away ) );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    // As high as 1, and as wide as the picture is.
    vec2 p = fragCoord / iResolution.y;
    float step = min( iTimeDelta, 0.033 );

    // What is here now was over there a moment ago.
    vec2 from = p - getCurrent( p ) * 0.055 * step;
    vec2 uv = from * iResolution.y / iResolution.xy;
    vec2 e = 1.0 / iResolution.xy;

    vec3 ink = texture( iChannel0, uv ).rgb;
    vec3 around = 0.25 * ( texture( iChannel0, uv + vec2( e.x, 0.0 ) ).rgb + texture( iChannel0, uv - vec2( e.x, 0.0 ) ).rgb
        + texture( iChannel0, uv + vec2( 0.0, e.y ) ).rgb + texture( iChannel0, uv - vec2( 0.0, e.y ) ).rgb );
    ink = mix( ink, around, 0.04 ) * exp( -0.05 * step );

    // Drops that fall by themselves, a new place and color every second or so.
    float wide = iResolution.x / iResolution.y;
    float beat = iTime * 1.1;
    float drop = floor( beat );
    vec2 place = vec2( wide * ( 0.15 + 0.7 * getChance( vec2( drop, 1.0 ) ) ), 0.15 + 0.7 * getChance( vec2( drop, 2.0 ) ) );
    vec3 tint = 0.5 + 0.5 * cos( 6.2831 * ( getChance( vec2( drop, 3.0 ) ) + vec3( 0.0, 0.33, 0.67 ) ) );
    float falls = smoothstep( 0.45, 0.0, fract( beat ) );
    ink += tint * tint * getBrush( p, place, 0.03 + 0.035 * getChance( vec2( drop, 4.0 ) ) ) * falls * 6.0 * step;

    // And the mouse.
    if ( iMouse.z > 0.0 ) {
        vec3 color = 0.5 + 0.5 * cos( iTime * 0.8 + vec3( 0.0, 2.1, 4.2 ) );
        ink += color * color * getBrush( p, iMouse.xy / iResolution.y, 0.035 ) * 9.0 * step;
    }

    fragColor = vec4( min( ink, 1.6 ), 1.0 );
}
