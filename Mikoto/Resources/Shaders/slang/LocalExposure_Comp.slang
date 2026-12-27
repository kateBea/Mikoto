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

// Fills and blurs the bilateral grid of local exposure ( base/LocalExposure.slang ).

#include "base/Base.slang"
#include "base/LocalExposure.slang"
#include "base/Luminance.slang"
#include "base/Memory_Helpers.slang"

static const uint kStageClear = 0;
static const uint kStageGather = 1;
static const uint kStageBlur = 2;

// One pixel in four is read.
static const uint kStride = 2;
static const float kFixedPoint = 255.0;

struct Parameters {
    Pointer mCells;   // two numbers per cell: the sum of the brightnesses in it, and how many there are
    uint mSource;     // the picture, or the grid to blur; the first blur reads the cells
    uint mTarget;
    uint3 mGridSize;
    uint mStage;
    int3 mDirection;
    uint mReadsCells;
    uint mTileSize;   // pixels
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) pictures;
MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) grids;
MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float4> ) targets;

uint GetCell( uint3 cell ) {
    return ( ( cell.z * parameters.mGridSize.y + cell.y ) * parameters.mGridSize.x + cell.x ) * 2 * sizeof( uint );
}

float2 LoadGrid( int3 cell ) {
    if ( any( cell < 0 ) || any( cell >= int3( parameters.mGridSize ) ) ) {
        return 0.0;
    }

    if ( parameters.mReadsCells == 0 ) {
        return grids[parameters.mSource].Load( int4( cell, 0 ) ).xy;
    }

    uint2 sum = LoadBufferValue<uint2>( parameters.mCells, GetCell( uint3( cell ) ) );
    float side = float( parameters.mTileSize ) / float( kStride );
    return float2( sum ) / float2( kFixedPoint, 1.0 ) / ( side * side );
}

[shader( "compute" )]
[numthreads( 4, 4, 4 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( parameters.mStage == kStageGather ) {
        uint width;
        uint height;
        pictures[parameters.mSource].GetDimensions( width, height );

        // The four layers of a group each take a quarter of the rows.
        uint2 pixel = uint2( thread.x, thread.y * 4 + thread.z ) * kStride;

        if ( pixel.x < width && pixel.y < height ) {
            float layer = GetLocalLayer( GetLuminance( max( pictures[parameters.mSource].Load( int3( pixel, 0 ) ).rgb, 0.0 ) ) );
            uint3 cell = uint3( pixel / parameters.mTileSize, min( uint( layer * float( kLocalLayers ) ), kLocalLayers - 1 ) );
            InterlockedAddBufferUint( parameters.mCells, GetCell( cell ), uint( layer * kFixedPoint + 0.5 ) );
            InterlockedAddBufferUint( parameters.mCells, GetCell( cell ) + sizeof( uint ), 1u );
        }

        return;
    }

    if ( any( thread >= parameters.mGridSize ) ) {
        return;
    }

    if ( parameters.mStage == kStageClear ) {
        StoreBufferValue( parameters.mCells, GetCell( thread ), uint2( 0 ) );
        return;
    }

    static const float kWeights[3] = { 6.0 / 16.0, 4.0 / 16.0, 1.0 / 16.0 };
    float2 sum = LoadGrid( int3( thread ) ) * kWeights[0];

    for ( int step = 1; step < 3; ++step ) {
        sum += ( LoadGrid( int3( thread ) + parameters.mDirection * step ) + LoadGrid( int3( thread ) - parameters.mDirection * step ) ) * kWeights[step];
    }

    targets[parameters.mTarget][thread] = float4( sum, 0.0, 0.0 );
}
