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

// The cells of Life.slang. One that lives stays alive with two or three neighbors; an empty one comes to life with three.
// x: alive, y: how long already, z: how warm its place still is.

#include "ShaderToyBuffer.slang"

// In pixels of the buffer.
static const float CELL = 5.0;

// Frames from one generation to the next.
static const int PAUSE = 5;

float getChance( vec2 cell ) {
    return fract( sin( dot( cell, vec2( 127.1, 311.7 ) ) ) * 43758.5453 );
}

// The left leaves at the right, and the top at the bottom.
vec4 getCell( vec2 cell ) {
    vec2 count = floor( iResolution.xy / CELL );
    return texelFetch( iChannel0, ivec2( mod( cell, count ) * CELL + 2.0 ), 0 );
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 cell = floor( fragCoord / CELL );
    vec4 state = getCell( cell );

    if ( iFrame == 0 ) {
        float alive = step( 0.72, getChance( cell ) );
        fragColor = vec4( alive, 0.0, alive, 1.0 );
        return;
    }

    if ( iFrame % PAUSE == 0 ) {
        float around = 0.0;

        for ( int y = -1; y <= 1; ++y ) {
            for ( int x = -1; x <= 1; ++x ) {
                around += x == 0 && y == 0 ? 0.0 : getCell( cell + vec2( float( x ), float( y ) ) ).x;
            }
        }

        float lives = around > 2.5 && around < 3.5 || state.x > 0.5 && around > 1.5 && around < 2.5 ? 1.0 : 0.0;
        state.y = lives * state.x * min( state.y + 0.035, 1.0 );
        state.x = lives;
    }

    // Life runs out of ideas, so now and then some falls from the sky.
    vec2 count = floor( iResolution.xy / CELL );
    float when = floor( iTime * 0.5 );
    vec2 place = floor( count * vec2( getChance( vec2( when, 1.0 ) ), getChance( vec2( when, 2.0 ) ) ) );

    if ( fract( iTime * 0.5 ) < 0.03 && length( cell - place ) < 7.0 ) {
        state.x = step( 0.55, getChance( cell + when ) );
    }

    if ( iMouse.z > 0.0 && length( cell - floor( iMouse.xy / CELL ) ) < 3.0 ) {
        state.x = step( 0.5, getChance( cell + float( iFrame ) ) );
    }

    state.z = max( state.x, state.z * 0.972 );
    fragColor = vec4( state.xyz, 1.0 );
}
