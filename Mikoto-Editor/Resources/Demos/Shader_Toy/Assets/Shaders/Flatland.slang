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

// Light in a flat world: three lamps that wander between walls, mirrors and glass. FlatlandBuffer.slang sends rays out of every
// pixel. Hold the mouse, and it is a lamp too.

#include "ShaderToy.slang"

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 uv = fragCoord / iResolution.xy;
    vec2 e = 1.0 / vec2( textureSize( iChannel0, 0 ) );
    vec4 here = texture( iChannel0, uv );

    // Neighbors with much the same light help against the noise; walls, whose alpha is different, don't.
    vec3 sum = here.rgb;
    float weight = 1.0;

    for ( int i = 1; i < 26; ++i ) {
        float angle = float( i ) * 2.4;
        vec4 near = texture( iChannel0, clamp( uv + sqrt( float( i ) ) * 1.25 * e * vec2( cos( angle ), sin( angle ) ), e, 1.0 - e ) );
        float same = exp( -60.0 * abs( near.a - here.a ) - 0.06 * float( i ) );
        sum += near.rgb * same;
        weight += same;
    }

    vec3 color = 0.32 * sum / weight;
    color = color * ( 2.51 * color + 0.03 ) / ( color * ( 2.43 * color + 0.59 ) + 0.14 );
    fragColor = vec4( pow( clamp( color, 0.0, 1.0 ), vec3( 0.4545 ) ), 1.0 );
}
