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

// The grid passes of order-independent transparency ( TransparencyModule; base/Transparency_
// Helpers ), one kernel with three modes:
//
// - Clear: zeroes the occupancy bits, the extinction grid and the per-cell opaque slices.
// - Warp: one thread turns the occupancy bits into the depth warp table. With N occupied virtual
//   slices and a budget of S physical ones, each physical slice takes g = ceil( N / S ) occupied
//   virtual slices in order:
//     warp( v ) = min( p( v ) / g, S - 1 ),   p( v ) = occupied virtual slices before v
//   so empty depth maps onto the next occupied slice and takes no slice of its own ( the talk
//   halves the virtual count until it fits; dividing by g packs the same way in one pass ).
// - Integrate: one thread per cell walks its slices from the camera, storing the transmittance
//   in front of each, T( s ) = exp( -sum_{k < s} sigma_k ), and the first slice that lets
//   nothing through.

#include "base/Transparency_Helpers.slang"

static const uint kTransparencyGroupSize = 64;

static const uint kModeClear = 0;
static const uint kModeWarp = 1;
static const uint kModeIntegrate = 2;

struct GridParameters {
    uint64_t mFrame;
    uint mMode;
    uint mCount;
    uint mDispatchWidth;
};

MKT_DECLARE_PUSH_CONSTANT( GridParameters, parameters );

uint PackTransmittance( float3 transmittance ) {
    uint3 bytes = uint3( saturate( transmittance ) * 255.0 + 0.5 );
    return bytes.x | ( bytes.y << 8 ) | ( bytes.z << 16 );
}

void Clear( TransparencyFrame frame, uint index ) {
    uint voxels = frame.mChannels * TransparencyCellCount( frame ) * frame.mSlices;

    if ( index < kTransparencyOccupancyWords ) {
        StoreBufferValue<uint>( frame.mOccupancy, index * sizeof( uint ), 0u );
    }

    if ( index < voxels ) {
        StoreBufferValue<uint>( frame.mExtinction, index * sizeof( uint ), 0u );
    }

    if ( index < TransparencyCellCount( frame ) ) {
        StoreBufferValue<uint>( frame.mOpaque, index * sizeof( uint ), frame.mSlices );
    }
}

void BuildWarp( TransparencyFrame frame ) {
    uint occupied = 0;

    for ( uint word = 0; word < kTransparencyOccupancyWords; ++word ) {
        occupied += countbits( LoadRWBufferValue<uint>( frame.mOccupancy, word * sizeof( uint ) ) );
    }

    uint group = max( ( occupied + frame.mSlices - 1 ) / frame.mSlices, 1u );
    uint before = 0;

    for ( uint slice = 0; slice < kTransparencyVirtualSlices; ++slice ) {
        StoreBufferValue<uint>( frame.mWarp, slice * sizeof( uint ), min( before / group, frame.mSlices - 1 ) );

        uint bits = LoadRWBufferValue<uint>( frame.mOccupancy, ( slice / 32 ) * sizeof( uint ) );
        before += ( bits >> ( slice % 32 ) ) & 1u;
    }
}

void Integrate( TransparencyFrame frame, uint cell ) {
    uint cells = TransparencyCellCount( frame );
    float3 depth = 0.0;
    uint opaque = frame.mSlices;

    for ( uint slice = 0; slice < frame.mSlices; ++slice ) {
        float3 transmittance = exp( -depth );
        StoreBufferValue<uint>( frame.mTransmittance, ( cell * frame.mSlices + slice ) * sizeof( uint ), PackTransmittance( transmittance ) );

        if ( opaque == frame.mSlices && max( transmittance.x, max( transmittance.y, transmittance.z ) ) < kTransparencyOpaque ) {
            opaque = slice;
        }

        for ( uint channel = 0; channel < 3; ++channel ) {
            uint source = min( channel, frame.mChannels - 1 );
            uint voxel = ( source * cells + cell ) * frame.mSlices + slice;
            depth[channel] += float( LoadRWBufferValue<uint>( frame.mExtinction, voxel * sizeof( uint ) ) ) / kTransparencyExtinctionScale;
        }
    }

    StoreBufferValue<uint>( frame.mOpaque, cell * sizeof( uint ), opaque );
}

[shader( "compute" )]
[numthreads( kTransparencyGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = thread.y * parameters.mDispatchWidth + thread.x;

    if ( index >= parameters.mCount ) {
        return;
    }

    TransparencyFrame frame = LoadTransparencyFrame( parameters.mFrame );

    switch ( parameters.mMode ) {
        case kModeClear:
            Clear( frame, index );
            break;
        case kModeWarp:
            BuildWarp( frame );
            break;
        default:
            Integrate( frame, index );
            break;
    }
}
