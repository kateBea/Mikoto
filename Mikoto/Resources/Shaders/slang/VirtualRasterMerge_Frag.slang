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

// Puts what VirtualRaster_Comp drew into the visibility buffer and its depth.

#include "base/VirtualDraw.slang"
#include "base/VirtualRaster.slang"
#include "base/VisibilityBuffer_Helpers.slang"

struct Parameters {
    uint64_t mTarget;
    uint64_t mClusters;// all lists
    uint mWidth;
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

struct MergedPixel {
    uint2 mVisibility : SV_Target0;
    float mDepth : SV_Depth;
};

[shader( "fragment" )]
MergedPixel main( float2 uv : TEXCOORD0, float4 position : SV_Position ) {
    uint2 pixel = uint2( position.xy );
    uint64_t packed = LoadBufferValue<uint64_t>( parameters.mTarget, ( pixel.y * parameters.mWidth + pixel.x ) * sizeof( uint64_t ) );
    if ( packed == kVirtualRasterEmpty ) {
        discard;
    }

    uint2 entry = LoadBufferValue<uint2>( parameters.mClusters, GetVirtualRasterEntry( packed ) * sizeof( uint2 ) );
    MergedPixel merged;
    merged.mVisibility = PackVisibility( entry.x & kVirtualDrawSlotMask, entry.y | GetVirtualRasterTriangle( packed ) );
    merged.mDepth = GetVirtualRasterDepth( packed );
    return merged;
}
