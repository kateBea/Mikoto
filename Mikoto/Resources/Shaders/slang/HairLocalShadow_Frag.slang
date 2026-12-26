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

// A strand in the map of a point or spot light: radial depth, as every caster there stores it. A map
// keeps one depth per texel, so a strand that covers part of one is in a share of its texels. The
// pattern differs per strand: many thin strands together cover what they should,
// 1 - ( 1 - c )^n, once the lookup averages over texels.

#include "base/HairShadow_Helpers.slang"

static const uint kHashSeed = 0x9e3779b9u;

// A number in 0..1 that is always the same for this texel and strand ( PCG, https://www.pcg-random.org ).
float GetThreshold( uint2 texel, uint strand ) {
    uint state = ( texel.x + texel.y * 4096u ) * 747796405u + strand * kHashSeed + 2891336453u;
    uint value = ( ( state >> ( ( state >> 28u ) + 4u ) ) ^ state ) * 277803737u;
    return float( ( ( value >> 22u ) ^ value ) >> 8u ) / 16777216.0;
}

[shader( "fragment" )]
float main( HairShadowVaryings input ) : SV_Depth {
    float depth = LocalShadowDepth( input.mWorld, parameters.mLight );
    if ( depth >= 1.0 || GetThreshold( uint2( input.mPosition.xy ), input.mStrand ) >= input.mCoverage ) {
        discard;
    }

    return depth;
}
