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

// A strand covers mCoverage of its texel-wide quad: it keeps that fraction of its texels, chosen
// by interleaved gradient noise over the cascade's pixels ( Jimenez, "Next Generation
// Post Processing in Call of Duty: Advanced Warfare", 2014 ). Shadow filtering then averages
// many strands into partial occlusion. The noise is fixed per texel, so shadows do not shimmer.

#include "base/HairShadow_Helpers.slang"

// noise( x, y ) = frac( c0 frac( c1 x + c2 y ) ), Jimenez's constants.
static const float3 kInterleavedGradient = float3( 0.06711056, 0.00583715, 52.9829189 );

[shader( "fragment" )]
void main( HairShadowVaryings input ) {
    float noise = frac( kInterleavedGradient.z * frac( dot( input.mPosition.xy, kInterleavedGradient.xy ) ) );

    if ( noise >= input.mCoverage ) {
        discard;
    }
}
