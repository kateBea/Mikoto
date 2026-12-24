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

// Lays out the gather's samples for this frame's lens and measures its opening, after the CPU's part
// of the frame ( DofFrame ) has arrived in the same buffer.

#include "base/DepthOfField.slang"

struct Parameters {
    Pointer mFrame;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

// Offsets point to foreground sources: the image has y down and the lens, seen from behind the
// camera, y up.
static const float2 kLensToImage = float2( 1.0, -1.0 );

// Every other ring is turned by half a sample, so samples don't line up along spokes. Its distance d
// from the centre goes in as d^2, the share of the area within it.
float2 GetKernelOffset( uint sample, DofFrame frame ) {
    uint ring = 0;

    while ( ring + 1 < frame.mRingCount && sample >= GetRingFirstSample( ring + 1 ) ) {
        ++ring;
    }

    uint count = GetRingSampleCount( ring );
    float turn = frac( ( float( sample - GetRingFirstSample( ring ) ) + 0.5 + 0.5 * float( ring & 1 ) ) / float( count ) );
    float distance = float( ring + 1 ) * GetRingSpacing( frame );
    return kLensToImage * SampleAperture( float2( turn, distance * distance ), GetAperture( frame ) );
}

// One lane per row of two offsets and per neighbour ( DepthOfFieldModule.cc dispatches enough ).
[shader( "compute" )]
[numthreads( kDofKernelGroupSize, 1, 1 )]
void main( uint lane : SV_DispatchThreadID ) {
    DofFrame frame = LoadBufferValue<DofFrame>( parameters.mFrame, 0 );

    if ( lane == 0 ) {
        StoreBufferValue<float>( parameters.mFrame, kDofApertureAreaOffset, GetApertureArea( GetAperture( frame ) ) );
    }

    if ( 2 * lane < frame.mSampleCount ) {
        StoreBufferValue<float4>( parameters.mFrame, kDofKernelOffset + lane * sizeof( float4 ),
            float4( GetKernelOffset( 2 * lane, frame ), GetKernelOffset( 2 * lane + 1, frame ) ) );
    }

    if ( lane < kDofNeighbourCount ) {
        int2 offset = int2( lane % uint( kDofFocusSide ), lane / uint( kDofFocusSide ) ) - kDofFocusReach;
        float2 lens = float2( offset ) * kLensToImage;
        float angle = any( offset != 0 ) ? atan2( lens.y, lens.x ) : 0.0;
        StoreBufferValue<float>( parameters.mFrame, kDofNeighbourOffset + lane * sizeof( float ), rcp( GetApertureRadius( angle, GetAperture( frame ) ) ) );
    }
}
