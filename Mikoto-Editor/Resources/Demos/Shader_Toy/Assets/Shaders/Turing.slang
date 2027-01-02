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

// How a leopard gets its spots: two substances that feed on each other and spread at different speeds. TuringBuffer.slang
// mixes them; this makes a relief of it. Hold the mouse to drop some in.

#include "ShaderToy.slang"

float getHeight( vec2 uv ) {
    return texture( iChannel0, uv ).y;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 uv = fragCoord / iResolution.xy;
    vec2 e = 1.2 / vec2( textureSize( iChannel0, 0 ) );

    float height = getHeight( uv );
    vec2 slope = vec2( getHeight( uv + vec2( e.x, 0.0 ) ) - getHeight( uv - vec2( e.x, 0.0 ) ), getHeight( uv + vec2( 0.0, e.y ) ) - getHeight( uv - vec2( 0.0, e.y ) ) );
    vec3 normal = normalize( vec3( -slope * 7.0, 1.0 ) );

    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    vec3 lamp = normalize( vec3( vec2( 0.9 * cos( iTime * 0.4 ), 0.9 * sin( iTime * 0.4 ) ) - 0.4 * p, 0.9 ) );
    float sun = max( dot( normal, lamp ), 0.0 );
    float shine = pow( max( dot( reflect( vec3( 0.0, 0.0, -1.0 ), normal ), lamp ), 0.0 ), 22.0 );

    float body = smoothstep( 0.10, 0.30, height );
    vec3 deep = mix( vec3( 0.03, 0.10, 0.17 ), vec3( 0.04, 0.28, 0.34 ), smoothstep( 0.0, 0.14, height ) );
    vec3 skin = mix( vec3( 0.95, 0.42, 0.16 ), vec3( 1.0, 0.82, 0.50 ), smoothstep( 0.22, 0.42, height ) );

    vec3 color = mix( deep, skin, body ) * ( 0.25 + 0.95 * sun ) + 0.40 * shine * ( 0.35 + 0.65 * body );
    color *= 1.05 - 0.18 * dot( p * 0.6, p * 0.6 );
    fragColor = vec4( pow( color, vec3( 0.8 ) ), 1.0 );
}
