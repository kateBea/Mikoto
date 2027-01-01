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

// Ink in water. InkBuffer.slang moves it and remembers it; this only shows what is there. Hold the mouse and move it.

#include "ShaderToy.slang"

vec3 getInk( vec2 uv ) {
    return texture( iChannel0, uv ).rgb;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 uv = fragCoord / iResolution.xy;
    vec2 e = vec2( 1.5 ) / vec2( textureSize( iChannel0, 0 ) );

    vec3 ink = getInk( uv );
    float amount = dot( ink, vec3( 0.333 ) );

    // Where there is more of it, the surface stands higher and catches light.
    float across = dot( getInk( uv + vec2( e.x, 0.0 ) ) - getInk( uv - vec2( e.x, 0.0 ) ), vec3( 0.333 ) );
    float upward = dot( getInk( uv + vec2( 0.0, e.y ) ) - getInk( uv - vec2( 0.0, e.y ) ), vec3( 0.333 ) );
    vec3 normal = normalize( vec3( -across, -upward, 0.09 ) );
    float shine = pow( max( dot( normal, normalize( vec3( -0.4, 0.55, 0.75 ) ) ), 0.0 ), 28.0 );

    // The ink takes its color's opposite out of white paper.
    vec3 paper = vec3( 0.965, 0.95, 0.92 ) * ( 1.0 - 0.18 * length( uv - 0.5 ) );
    vec3 color = paper * exp( -1.9 * ( amount * 3.0 - ink ) * 0.72 );
    color += 0.16 * shine * smoothstep( 0.02, 0.4, amount );

    fragColor = vec4( color, 1.0 );
}
