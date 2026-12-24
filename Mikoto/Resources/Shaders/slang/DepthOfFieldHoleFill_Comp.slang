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

// Guesses what is behind the edge of a blurred foreground object, where the blur lets the hidden
// surface show through: the visible surfaces around it that are farther away. Output is premultiplied.

#include "base/DepthOfField.slang"

struct Parameters {
    Pointer mFrame;
    uint mSource;
    uint mTiles;
    uint mForeground;
    uint mOutput;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

// Coverage above which the foreground hides everything behind it.
static const float kOpaqueCoverage = 0.999;

// Enough of the kernel to fill a hole completely: along a straight edge, half of it sees past.
static const float kCompleteShare = 0.5;

[shader( "compute" )]
[numthreads( kDofTileSize, kDofTileSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint3 group : SV_GroupID ) {
    DofFrame frame = LoadBufferValue<DofFrame>( parameters.mFrame, 0 );

    if ( any( thread.xy >= uint2( frame.mHalfWidth, frame.mHalfHeight ) ) ) {
        return;
    }

    float4 center = DofLoad( parameters.mSource, int2( thread.xy ) );
    float4 result = 0.0;

    if ( -2.0 * center.a > kDofLayerFadeStart && DofLoad( parameters.mForeground, int2( thread.xy ) ).a < kOpaqueCoverage ) {
        float radius = -DofLoad( parameters.mTiles, int2( group.xy ) ).x;
        float total = 0.0;
        float seen = 0.0;

        for ( uint sample = 0; sample < frame.mSampleCount; ++sample ) {
            float2 offset = LoadKernelOffset( parameters.mFrame, sample ) * radius;
            float4 source = DofLoad( parameters.mSource, int2( round( float2( thread.xy ) + offset ) ) );

            // From nothing at this surface's depth to all of it halfway to the focus plane.
            float farther = saturate( ( source.a - center.a ) / ( 0.5 * abs( center.a ) ) );
            float weight = farther / ( 1.0 + dot( offset, offset ) );
            result.rgb += source.rgb * weight;
            total += weight;
            seen += farther;
        }

        if ( total > 0.0 ) {
            result = float4( result.rgb / total, 1.0 ) * saturate( seen / ( kCompleteShare * float( frame.mSampleCount ) ) );
        }
    }

    dofOutputs[parameters.mOutput][thread.xy] = float4( DofClampColor( result.rgb ), result.a );
}
