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

// Depth-pyramid construction follows the compute reduction in Vulkan Guide:
// https://vkguide.dev/docs/gpudriven/compute_culling/#occlusion-culling
// Mikoto uses ordinary Z (near=0, far=1), so each parent stores MAX, not
// the MIN used by the sample's reversed-Z code. Explicit loads need no min/max sampler.
#include "base/Base.slang"
#include "base/Memory_Helpers.slang"

static const uint kHiZBuildGroupSize = 8;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float> ) sources;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float> ) targets;

struct Parameters {
    uint mSource;// the depth for the first level, else the level above in targets
    uint mTarget;
    uint2 mSourceSize;
    uint2 mTargetSize;
    uint mCopy;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

[shader( "compute" )]
[numthreads( kHiZBuildGroupSize, kHiZBuildGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint2 pixel = thread.xy;
    if ( any( pixel >= parameters.mTargetSize ) ) {
        return;
    }

    if ( parameters.mCopy != 0 ) {
        targets[parameters.mTarget][pixel] = sources[parameters.mSource].Load( int3( pixel, 0 ) );
        return;
    }

    // A mip rounds an odd size down, so its last row and column also cover the one left over.
    uint2 first = pixel * 2;
    uint2 last = select( pixel + 1 == parameters.mTargetSize, parameters.mSourceSize - 1, first + 1 );
    float depth = 0.0;
    for ( uint y = first.y; y <= last.y; ++y ) {
        for ( uint x = first.x; x <= last.x; ++x ) {
            depth = max( depth, targets[parameters.mSource][uint2( x, y )] );
        }
    }
    targets[parameters.mTarget][pixel] = depth;
}
