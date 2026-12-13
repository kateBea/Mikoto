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

// The grooms' density grids ( base/Hair_Types.slang ), in two dispatches:
//
//   clear:  one thread per cell of every groom
//   splat:  one thread per strand; each segment adds its projected area 2 r l to the cell of its
//           midpoint, in fixed point ( kHairDensityScale )

#include "base/Hair_Types.slang"

MKT_DECLARE_PUSH_CONSTANT( HairParameters, parameters );

static const uint kDensityClear = 0;

[shader( "compute" )]
[numthreads( kHairGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = HairDispatchIndex( thread, parameters.mDispatchWidth );

    if ( index >= parameters.mCount ) {
        return;
    }

    if ( parameters.mMode == kDensityClear ) {
        StoreBufferValue<uint>( parameters.mDensity, index * sizeof( uint ), 0u );
        return;
    }

    HairStrandRecord strand = LoadHairStrand( parameters.mStrands, index );
    HairGroomRecord groom = LoadHairGroom( parameters.mGrooms, strand.mGroom );

    uint count = min( groom.mLayout.z, kHairMaximumPoints );
    uint first = HairFirstPoint( groom, index );
    float4 a = LoadBufferValue<float4>( parameters.mPositions, first * sizeof( float4 ) );

    for ( uint i = 1; i < count; ++i ) {
        float4 b = LoadBufferValue<float4>( parameters.mPositions, ( first + i ) * sizeof( float4 ) );
        float area = length( b.xyz - a.xyz ) * ( a.w + b.w );
        uint cell = HairDensityCell( groom, ( a.xyz + b.xyz ) * 0.5 );

        InterlockedAddBufferUint( parameters.mDensity, cell * sizeof( uint ), uint( area * kHairDensityScale + 0.5 ) );
        a = b;
    }
}
