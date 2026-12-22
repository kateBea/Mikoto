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

// The smallest CoCs inside each tile's gather, so a gather knows whether its blur is uniform.

#include "base/DepthOfField.slang"

struct Parameters {
    Pointer mFrame;
    uint mTiles;
    uint mReach;
    uint mOutput;
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    DofFrame frame = LoadBufferValue<DofFrame>( parameters.mFrame, 0 );
    int2 tileCount = int2( uint2( frame.mHalfWidth, frame.mHalfHeight ) + kDofTileSize - 1 ) / int( kDofTileSize );
    int2 tile = int2( thread.xy );

    if ( any( tile >= tileCount ) ) {
        return;
    }

    float4 bounds = DofLoad( parameters.mReach, tile );
    float kernel = max( -bounds.x, bounds.w );

    if ( kernel > kDofFocusRadius ) {
        int reach = int( ceil( kernel / float( kDofTileSize ) ) ) + 1;

        for ( int y = -reach; y <= reach; ++y ) {
            for ( int x = -reach; x <= reach; ++x ) {
                int2 source = tile + int2( x, y );
                float separation = length( max( abs( float2( x, y ) ) - 1.0, 0.0 ) ) * float( kDofTileSize ) - 1.0;

                if ( any( source < 0 ) || any( source >= tileCount ) || separation > kernel ) {
                    continue;
                }

                float4 candidate = DofLoad( parameters.mTiles, source );
                bounds.y = max( bounds.y, candidate.y );
                bounds.z = min( bounds.z, candidate.z );
            }
        }
    }

    dofOutputs[parameters.mOutput][thread.xy] = bounds;
}
