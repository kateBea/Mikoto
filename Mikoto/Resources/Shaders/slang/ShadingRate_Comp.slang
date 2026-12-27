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


// How much the light differs in each tile of the finished picture, for the next frame's choice of the shading rate
// ( base/ShadingRate.slang ).

#include "base/Base.slang"
#include "base/ShadingRate.slang"

struct Parameters {
    uint mColor;
    uint mSurface;
    uint mChange;// one texel for each tile
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) colors;
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint4> ) surfaces;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

static const float kDark = 1e-3;// nobody sees changes below it
static const float kNoLight = -1e6;

groupshared float sStops[kSurfaceTileSize][kSurfaceTileSize];
groupshared uint sChange;

[shader( "compute" )]
[numthreads( kSurfaceTileSize, kSurfaceTileSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 lane : SV_GroupThreadID, uint index : SV_GroupIndex ) {
    if ( index == 0 ) {
        sChange = 0;
    }

    uint2 size;
    surfaces[parameters.mSurface].GetDimensions( size.x, size.y );
    float stops = kNoLight;

    if ( all( thread.xy < size ) ) {
        uint4 surface = surfaces[parameters.mSurface].Load( int3( thread.xy, 0 ) );

        if ( CanShareLight( surface ) ) {
            float3 light = colors[parameters.mColor].Load( int3( thread.xy, 0 ) ).rgb / GetSurfaceReflectance( surface );
            stops = log2( max( dot( light, float3( 0.2126, 0.7152, 0.0722 ) ), kDark ) );
        }
    }

    sStops[lane.y][lane.x] = stops;
    GroupMemoryBarrierWithGroupSync();

    // A pixel that can't share its light keeps the whole tile at the full rate.
    float change = stops == kNoLight ? kRateMostChange : 0.0;
    uint2 beside = lane.xy + 1;

    if ( beside.x < kSurfaceTileSize ) {
        change = max( change, abs( sStops[lane.y][beside.x] - stops ) );
    }

    if ( beside.y < kSurfaceTileSize ) {
        change = max( change, abs( sStops[beside.y][lane.x] - stops ) );
    }

    InterlockedMax( sChange, asuint( min( change, kRateMostChange ) ) );
    GroupMemoryBarrierWithGroupSync();

    if ( index == 0 ) {
        images[parameters.mChange][group.xy] = float4( asfloat( sChange ) / kRateMostChange );
    }
}
