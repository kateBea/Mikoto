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

// Strands that are not guides follow theirs ( HairWorld, phase 35b ), one thread per strand.
// Point i of a follower is its own pose plus how far its guide's point i moved off the guide's
// pose, in the root frame F they share:
//
//   x_i = F r_i + ( g_i - F q_i )
//
// with r the follower's rest points, q the guide's and g the guide's simulated points. Roots are
// pinned on the guide, so followers stay on the scalp; clumps keep followers near their guide,
// where a shared displacement holds ( UE5 groom guides, AMD TressFX follow hair ).

#include "base/Hair_Types.slang"

MKT_DECLARE_PUSH_CONSTANT( HairParameters, parameters );

[shader( "compute" )]
[numthreads( kHairGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = HairDispatchIndex( thread, parameters.mDispatchWidth );

    if ( index >= parameters.mCount ) {
        return;
    }

    HairStrandRecord strand = LoadHairStrand( parameters.mStrands, index );

    if ( strand.mGuide == index ) {
        return;
    }

    HairGroomRecord groom = LoadHairGroom( parameters.mGrooms, strand.mGroom );
    float4x4 frame = HairRootFrame( strand, groom, parameters.mFrames );
    float scale = HairFrameScale( frame );

    uint count = min( groom.mLayout.z, kHairMaximumPoints );
    uint first = HairFirstPoint( groom, index );
    uint guideFirst = HairFirstPoint( groom, strand.mGuide );

    RWBufferReference<float4> positions = ( RWBufferReference<float4> )parameters.mPositions;

    for ( uint i = 0; i < count; ++i ) {
        float4 rest = LoadBufferValue<float4>( parameters.mRest, ( first + i ) * sizeof( float4 ) );
        float3 guideRest = LoadBufferValue<float4>( parameters.mRest, ( guideFirst + i ) * sizeof( float4 ) ).xyz;
        float3 displacement = positions[guideFirst + i].xyz - mul( frame, float4( guideRest, 1.0 ) ).xyz;

        positions[first + i] = float4( mul( frame, float4( rest.xyz, 1.0 ) ).xyz + displacement, rest.w * scale );
    }
}
