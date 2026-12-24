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

// The grooms' density grids ( base/Hair_Types.slang ), in three dispatches:
//
//   clear:   one thread per word of every groom's block ( its box header and its cells )
//   bounds:  one thread per strand; widens its groom's box to hold the strand's points
//   splat:   one thread per strand; each segment adds its projected area 2 r l to the cell of its
//            midpoint in that box, in fixed point ( kHairDensityScale )

#include "base/Hair_Types.slang"

MKT_DECLARE_PUSH_CONSTANT( HairParameters, parameters );

// HairWorld's kDensity* modes.
static const uint kDensityClear = 0;
static const uint kDensitySplat = 1;
static const uint kDensityBounds = 2;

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

    // The strand's own box first, then six atomics for the whole strand.
    if ( parameters.mMode == kDensityBounds ) {
        float3 minimum = a.xyz;
        float3 maximum = a.xyz;

        for ( uint i = 1; i < count; ++i ) {
            float3 point = LoadBufferValue<float4>( parameters.mPositions, ( first + i ) * sizeof( float4 ) ).xyz;
            minimum = min( minimum, point );
            maximum = max( maximum, point );
        }

        HairDensityIncludeBox( parameters.mDensity, groom.mOptions.z, minimum, maximum );
        return;
    }

    HairDensityBox box = LoadHairDensityBox( parameters.mDensity, groom );

    for ( uint i = 1; i < count; ++i ) {
        float4 b = LoadBufferValue<float4>( parameters.mPositions, ( first + i ) * sizeof( float4 ) );
        float area = length( b.xyz - a.xyz ) * ( a.w + b.w );
        uint cell = HairDensityCell( groom, box, ( a.xyz + b.xyz ) * 0.5 );

        InterlockedAddBufferUint( parameters.mDensity, cell * sizeof( uint ), uint( area * kHairDensityScale + 0.5 ) );
        a = b;
    }
}
