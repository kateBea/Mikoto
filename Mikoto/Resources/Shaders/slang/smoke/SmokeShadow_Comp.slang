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

// How much smoke lies between each place of a volume and the sun, and above it: what makes smoke dark on its far
// side and underneath. Marched once a frame for everyone who looks at it.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/SmokeVoxels.slang"

// SmokeShadowParameters in SmokeVolume.cc.
struct Parameters {
    uint64_t mData;
    uint mBrickX;
    uint mBrickY;
    uint mBrickZ;
    uint mVoxels;
    uint mMaxima;
    uint mShadows;
    float mVoxelSize;
    uint mPadding0;
    uint mPadding1;
    uint mPadding2;
    float4 mToSun;// in the box's own directions; w: 0 without a sun
    float4 mUp;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kShadowSteps = 14;

// Whoever filters reads one cell further than there is smoke.
bool IsNearSmoke( SmokeGrid grid, int3 brick ) {
    for ( uint index = 0; index < 27; ++index ) {
        int3 neighbour = brick + int3( index % 3, index / 3 % 3, index / 9 ) - 1;

        if ( all( neighbour >= 0 ) && all( neighbour < int3( grid.mBricks ) ) &&
             LoadRWBufferValue<float>( grid.mData, grid.mMaxima + GetSmokeBrickIndex( grid.mBricks, uint3( neighbour ) ) * sizeof( float ) ) > 0.0 ) {
            return true;
        }
    }

    return false;
}

float LoadDensity( SmokeGrid grid, int3 voxel ) {
    if ( any( voxel < 0 ) || any( voxel >= int3( grid.mBricks * kSmokeBrickSide ) ) ) {
        return 0.0;
    }

    uint index = GetSmokeVoxelIndex( grid.mBricks, uint3( voxel ) );
    uint word = LoadRWBufferValue<uint>( grid.mData, grid.mVoxels + ( index >> 1u ) * sizeof( uint ) );
    return UnpackSmoke( ( index & 1u ) != 0 ? word >> 16u : word ).x;
}

// Steps grow on the way: what is close casts the sharpest shadow. The nearest voxel is enough for them.
float MarchDepth( SmokeGrid grid, float3 voxel, float3 direction ) {
    float3 size = float3( grid.mBricks * kSmokeBrickSide );
    float3 ends = select( direction > 0.0, size - voxel, -voxel ) / select( abs( direction ) < 1e-6, float3( 1e-6 ), direction );
    float length = max( min( ends.x, min( ends.y, ends.z ) ), 0.0 );
    float depth = 0.0;

    for ( uint step = 0; step < kShadowSteps; ++step ) {
        float begin = float( step ) / float( kShadowSteps );
        float end = float( step + 1 ) / float( kShadowSteps );
        float along = length * 0.5 * ( begin * begin + end * end );
        depth += LoadDensity( grid, int3( floor( voxel + direction * along ) ) ) * ( end * end - begin * begin );
    }

    return depth * length * parameters.mVoxelSize;
}

[shader( "compute" )]
[numthreads( kSmokeShadowSide, kSmokeShadowSide, kSmokeShadowSide )]
void main( uint3 cell : SV_DispatchThreadID, uint3 brick : SV_GroupID ) {
    SmokeGrid grid;
    grid.mData = parameters.mData;
    grid.mBricks = uint3( parameters.mBrickX, parameters.mBrickY, parameters.mBrickZ );
    grid.mVoxels = parameters.mVoxels;
    grid.mMaxima = parameters.mMaxima;
    grid.mShadows = parameters.mShadows;

    float2 depth = float2( 0.0 );

    if ( IsNearSmoke( grid, int3( brick ) ) ) {
        float3 voxel = 2.0 * float3( cell ) + 1.0;
        depth.x = parameters.mToSun.w > 0.0 ? MarchDepth( grid, voxel, parameters.mToSun.xyz ) : 0.0;
        depth.y = MarchDepth( grid, voxel, parameters.mUp.xyz );
    }

    StoreBufferValue<uint>( grid.mData, grid.mShadows + GetBrickedIndex( grid.mBricks, cell, kSmokeShadowSide ) * sizeof( uint ), f32tof16( depth.x ) | f32tof16( depth.y ) << 16u );
}
