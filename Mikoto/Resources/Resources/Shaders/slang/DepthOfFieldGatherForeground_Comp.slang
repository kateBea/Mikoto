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

// Gathers what is in front of the focus plane. Output is premultiplied by how much of the pixel
// the blurred foreground covers.

#include "base/DepthOfField.slang"

struct Parameters {
    uint4 mSource;// the gather's source and its three coarser levels
    Pointer mFrame;
    uint mTiles;
    uint mOutput;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

float4 GatherForeground( float2 pixel, float4 tile, DofFrame frame ) {
    float radius = -tile.x;
    bool uniform = IsUniformForeground( tile );
    uint mip = GetGatherMip( radius, uniform, frame );
    float3 color = 0.0;

    // Every sample's disk covers the pixel: a plain average.
    if ( uniform && 2.0 * radius >= kDofLayerFadeEnd ) {
        for ( uint sample = 0; sample < frame.mSampleCount; ++sample ) {
            color += LoadGatherSource( parameters.mSource, pixel + LoadKernelOffset( parameters.mFrame, sample ) * radius, mip ).rgb;
        }

        return float4( color / float( frame.mSampleCount ), 1.0 );
    }

    float spacing = GetRingSpacing( frame );
    float softness = max( radius * spacing, 1.0 );
    float sampleArea = radius * radius / float( frame.mSampleCount );
    float coverage = 0.0;

    for ( uint ring = 0; ring < frame.mRingCount; ++ring ) {
        float distance = float( ring + 1 ) * spacing * radius;
        uint first = GetRingFirstSample( ring );

        for ( uint index = 0; index < GetRingSampleCount( ring ); ++index ) {
            float2 offset = LoadKernelOffset( parameters.mFrame, first + index ) * radius;
            float4 source = LoadGatherSource( parameters.mSource, pixel + offset, mip );

            if ( source.a >= 0.0 ) {
                continue;
            }

            // Two foreground samples on opposite sides close the gap between them: the wider blur
            // of the pair decides whether they meet here.
            float opposite = LoadGatherSource( parameters.mSource, pixel - offset, mip ).a;
            float reach = max( -min( source.a, opposite ), 0.5 );

            // A disk spreads its light over coc^2, and each sample stands for sampleArea of them.
            float weight = GetIntersection( reach, distance, softness ) * GetLayerWeight( -2.0 * source.a ) * sampleArea / max( source.a * source.a, 0.25 );
            color += source.rgb * weight;
            coverage += weight;
        }
    }

    return float4( color / max( coverage, 1e-5 ), 1.0 ) * saturate( coverage );
}

[shader( "compute" )]
[numthreads( kDofTileSize, kDofTileSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID, uint3 group : SV_GroupID ) {
    DofFrame frame = LoadBufferValue<DofFrame>( parameters.mFrame, 0 );

    if ( any( thread.xy >= uint2( frame.mHalfWidth, frame.mHalfHeight ) ) ) {
        return;
    }

    // The group is a tile: all its pixels take the same path.
    float4 tile = DofLoad( parameters.mTiles, int2( group.xy ) );
    float4 result = -2.0 * tile.x > kDofLayerFadeStart ? GatherForeground( float2( thread.xy ), tile, frame ) : 0.0;
    dofOutputs[parameters.mOutput][thread.xy] = float4( DofClampColor( result.rgb ), result.a );
}
