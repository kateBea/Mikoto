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

// Overdraw heat colour shared by the overdraw debug passes.

#pragma once

// stop = clamp( log2( count ), 0, 5 ): one layer is blue and each doubling advances one stop
// ( cyan, green, yellow, red ), reaching white at 32+. Zero remains black, so empty pixels and
// an empty scene are unambiguous.
float3 OverdrawColor( float count ) {
    static const uint kStopCount = 6;
    static const float3 kColors[kStopCount] = {
        float3( 0.05, 0.15, 1.0 ),
        float3( 0.0, 0.85, 1.0 ),
        float3( 0.05, 0.95, 0.15 ),
        float3( 1.0, 0.85, 0.0 ),
        float3( 1.0, 0.05, 0.0 ),
        float3( 1.0, 1.0, 1.0 ),
    };

    if ( count < 0.5 ) {
        return float3( 0.0 );
    }

    float stop = clamp( log2( max( count, 1.0 ) ), 0.0, float( kStopCount - 1 ) );
    uint lower = uint( stop );
    uint upper = min( lower + 1, kStopCount - 1 );

    return lerp( kColors[lower], kColors[upper], frac( stop ) );
}
