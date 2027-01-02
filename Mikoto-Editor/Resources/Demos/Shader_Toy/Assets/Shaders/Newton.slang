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

// Newton's way to solve an equation, from every pixel. Five answers, five colors: where they meet, nobody agrees. Drag to
// make the steps longer or askew.

#include "ShaderToy.slang"

static const int STEPS = 44;
static const int ANSWERS = 5;

vec2 multiply( vec2 a, vec2 b ) {
    return vec2( a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x );
}

vec2 divide( vec2 a, vec2 b ) {
    return vec2( a.x * b.x + a.y * b.y, a.y * b.x - a.x * b.y ) / max( dot( b, b ), 1e-9 );
}

vec2 getAnswer( int index ) {
    float i = float( index );
    float angle = i * 1.2566 + 0.10 * iTime;
    return ( 0.85 + 0.25 * sin( iTime * 0.23 + i * 2.1 ) ) * vec2( cos( angle ), sin( angle ) );
}

vec3 getColor( vec2 z ) {
    vec2 stride = vec2( 1.0, 0.0 ) + 0.55 * iDrag + 0.12 * vec2( sin( iTime * 0.19 ), cos( iTime * 0.27 ) );
    float took = 0.0;
    float close = 10.0;
    int which = 0;

    for ( int i = 0; i < STEPS; ++i ) {
        // The equation's value through its slope, which is one over this sum.
        vec2 sum = vec2( 0.0 );
        close = 1e9;

        for ( int k = 0; k < ANSWERS; ++k ) {
            vec2 away = z - getAnswer( k );
            sum += divide( vec2( 1.0, 0.0 ), away );

            if ( dot( away, away ) < close ) {
                close = dot( away, away );
                which = k;
            }
        }

        if ( close < 1e-5 ) {
            break;
        }

        z -= multiply( stride, divide( vec2( 1.0, 0.0 ), sum ) );
        took += 1.0;
    }

    // Without steps between the counts.
    took -= clamp( log( 1e-5 / max( close, 1e-12 ) ) / 8.0, 0.0, 1.0 );
    vec3 tint = 0.5 + 0.5 * cos( float( which ) * 1.2566 + vec3( 0.3, 2.3, 4.4 ) );
    float light = exp( -0.085 * took );
    return mix( vec3( 1.0, 0.95, 0.85 ), tint, 0.90 ) * 1.35 * light * ( 0.82 + 0.18 * cos( took * 2.4 ) );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec3 color = vec3( 0.0 );

    for ( int i = 0; i < 4; ++i ) {
        vec2 shift = vec2( mod( float( i ), 2.0 ), floor( float( i ) * 0.5 ) ) * 0.5 - 0.25;
        color += getColor( 1.35 * ( 2.0 * ( fragCoord + shift ) - iResolution.xy ) / iResolution.y );
    }

    fragColor = vec4( pow( color * 0.25, vec3( 0.9 ) ), 1.0 );
}
