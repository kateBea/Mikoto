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

// The CoC bounds of each tile's own pixels.

#include "base/DepthOfField.slang"

struct Parameters {
    uint mInput;
    uint mOutput;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

static const uint kTileLanes = kDofTileSize * kDofTileSize;

groupshared float4 bounds[kTileLanes];

[shader( "compute" )]
[numthreads( kDofTileSize, kDofTileSize, 1 )]
void main( uint3 group : SV_GroupID, uint3 thread : SV_DispatchThreadID, uint lane : SV_GroupIndex ) {
    float coc = DofLoad( parameters.mInput, int2( thread.xy ) ).a;
    bounds[lane] = float4( min( coc, 0.0 ).xx, max( coc, 0.0 ).xx );

    // Halve the lanes until lane 0 holds them all.
    GroupMemoryBarrierWithGroupSync();

    for ( uint stride = kTileLanes / 2; stride > 0; stride >>= 1 ) {
        if ( lane < stride ) {
            float4 a = bounds[lane];
            float4 b = bounds[lane + stride];
            bounds[lane] = float4( min( a.x, b.x ), max( a.y, b.y ), min( a.z, b.z ), max( a.w, b.w ) );
        }

        GroupMemoryBarrierWithGroupSync();
    }

    if ( lane == 0 ) {
        dofOutputs[parameters.mOutput][group.xy] = bounds[0];
    }
}
