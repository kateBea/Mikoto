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

// The sea in the evening: waves on waves, each turned a little against the one before. Drag to look around.

#include "ShaderToy.slang"

static const int STEPS = 70;

// Waves with pointed crests: each one pushes the next a little aside.
float getWaves( vec2 p, int count ) {
    float sum = 0.0;
    float share = 1.0;
    float total = 0.0;
    float angle = 0.4;
    float size = 0.55;
    float speed = 1.1;

    for ( int i = 0; i < count; ++i ) {
        vec2 way = vec2( cos( angle ), sin( angle ) );
        float at = dot( p, way ) * size + iTime * speed;
        float wave = exp( sin( at ) - 1.0 );
        p -= way * wave * cos( at ) * share * 0.32;
        sum += wave * share;
        total += share;
        share *= 0.80;
        size *= 1.19;
        speed *= 1.07;
        angle += 2.1;
    }

    return sum / total;
}

vec3 getSun() {
    return normalize( vec3( 0.25, 0.13, 1.0 ) );
}

vec3 getSky( vec3 direction ) {
    float height = max( direction.y, 0.0 );
    float sun = max( dot( direction, getSun() ), 0.0 );
    vec3 sky = mix( vec3( 1.0, 0.50, 0.24 ), vec3( 0.11, 0.18, 0.42 ), pow( min( height * 1.9, 1.0 ), 0.42 ) );
    sky += vec3( 1.0, 0.45, 0.15 ) * 0.55 * pow( sun, 9.0 );

    // Streaks of cloud, which the sun colors from below.
    vec2 at = direction.xz / ( height + 0.10 );
    float streaks = sin( at.x * 0.9 + 0.5 * sin( at.y * 0.35 + iTime * 0.02 ) ) * sin( at.y * 1.7 + sin( at.x * 0.6 ) + iTime * 0.03 );
    sky = mix( sky, vec3( 1.0, 0.46, 0.34 ), 0.42 * smoothstep( 0.25, 1.0, streaks ) * smoothstep( 0.03, 0.2, height ) );
    return sky + vec3( 1.0, 0.85, 0.6 ) * 6.0 * smoothstep( 0.99925, 0.9997, sun );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    float deep = 1.1;
    vec3 eye = vec3( 0.0, 0.85 + 0.12 * sin( iTime * 0.6 ), iTime * 0.5 );

    vec2 look = vec2( 0.10 * sin( iTime * 0.1 ), -0.06 + 0.02 * sin( iTime * 0.53 ) ) + vec2( 3.0, 1.0 ) * iDrag;
    vec3 direction = normalize( vec3( p, 1.7 ) );
    direction.yz = mat2( cos( look.y ), -sin( look.y ), sin( look.y ), cos( look.y ) ) * direction.yz;
    direction.xz = mat2( cos( look.x ), sin( look.x ), -sin( look.x ), cos( look.x ) ) * direction.xz;

    vec3 color = getSky( direction );

    if ( direction.y < -0.002 ) {
        // Between the highest crest and the deepest valley.
        float way = eye.y / -direction.y;
        float end = ( eye.y + deep ) / -direction.y;
        way = max( way - 0.2, 0.0 );

        for ( int i = 0; i < STEPS; ++i ) {
            vec3 at = eye + direction * way;
            float above = at.y - ( getWaves( at.xz, 12 ) - 1.0 ) * deep;

            if ( above < 0.002 * way || way > end ) {
                break;
            }

            way += above * 0.8;
        }

        vec3 at = eye + direction * way;
        float e = 0.008 + 0.0035 * way;
        float here = getWaves( at.xz, 30 );
        vec3 normal = normalize( vec3( ( here - getWaves( at.xz + vec2( e, 0.0 ), 30 ) ) * deep, e, ( here - getWaves( at.xz + vec2( 0.0, e ), 30 ) ) * deep ) );
        normal = normalize( mix( normal, vec3( 0.0, 1.0, 0.0 ), 0.75 * min( way / 60.0, 1.0 ) ) );

        float mirror = 0.03 + 0.97 * pow( 1.0 - max( dot( normal, -direction ), 0.0 ), 5.0 );
        vec3 back = reflect( direction, normal );
        back.y = abs( back.y );

        // Thin crests let the light of the sun through.
        vec3 water = vec3( 0.012, 0.060, 0.085 ) + vec3( 0.06, 0.26, 0.24 ) * 0.8 * smoothstep( 0.25, 0.85, here ) * ( 0.4 + 0.6 * max( dot( direction, getSun() ), 0.0 ) );
        color = mix( mix( water, getSky( back ), mirror ), color, smoothstep( 20.0, 170.0, way ) );
    }

    fragColor = vec4( pow( color / ( 1.0 + 0.35 * color ), vec3( 0.65 ) ), 1.0 );
}
