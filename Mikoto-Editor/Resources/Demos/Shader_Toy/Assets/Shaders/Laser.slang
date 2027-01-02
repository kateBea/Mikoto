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

// A white laser meets prisms and balls of glass in fog. LaserBuffer.slang follows the light, one color at a time; the longer
// you look, the finer it gets. Drag sideways to turn the first prism, and up or down to move the camera.

#include "ShaderToy.slang"

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 uv = fragCoord / iResolution.xy;
    vec2 e = 1.0 / vec2( textureSize( iChannel0, 0 ) );
    vec3 color = max( texture( iChannel0, max( uv, 2.0 * e ) ).rgb, 0.0 ) * 1.0;

    // Bright places shine over their edges.
    vec3 glow = vec3( 0.0 );

    for ( int i = 0; i < 24; ++i ) {
        float angle = float( i ) * 2.4;
        float radius = sqrt( float( i ) + 0.5 ) * 5.0;
        vec3 near = texture( iChannel0, clamp( uv + radius * e * vec2( cos( angle ), sin( angle ) ), 2.0 * e, 1.0 - e ) ).rgb;
        glow += min( max( near - 1.0, 0.0 ), 6.0 ) / 24.0;
    }

    color += glow * 0.22;

    // Light without an end, on a screen with one.
    color = color * ( 2.51 * color + 0.03 ) / ( color * ( 2.43 * color + 0.59 ) + 0.14 );
    fragColor = vec4( pow( clamp( color, 0.0, 1.0 ), vec3( 0.4545 ) ), 1.0 );
}
