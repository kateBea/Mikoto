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

// Yours to change. Save the file while the game runs, and the picture follows.

#include "ShaderToy.slang"

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    // From -1 to 1 up the picture, and as far as it goes to the sides.
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    vec2 mouse = ( 2.0 * iMouse.xy - iResolution.xy ) / iResolution.y;

    // Three rings that drift apart, one for each color.
    vec3 color = vec3( 0.0 );

    for ( int i = 0; i < 3; ++i ) {
        float turn = iTime * 0.7 + float( i ) * 2.094;
        vec2 middle = 0.28 * vec2( cos( turn ), sin( turn ) );
        float ring = abs( length( p - middle ) - 0.55 - 0.08 * sin( iTime * 1.3 + float( i ) ) );
        color[i] = 0.012 / ( ring + 0.008 );
    }

    // And a light where you hold the mouse.
    if ( iMouse.z > 0.0 ) {
        color += vec3( 1.0, 0.7, 0.3 ) * 0.03 / length( p - mouse );
    }

    fragColor = vec4( pow( min( color, 1.0 ), vec3( 0.8 ) ), 1.0 );
}
