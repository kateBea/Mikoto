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

// Gathers what is behind the focus plane, far to near, so near blur covers far blur. Sharp surfaces
// can take part of the kernel, and what is left stands for the whole. A second output tells the
// sprites how far the visible blur is.

#include "base/DepthOfField.slang"

struct Parameters {
    uint4 mSource;// the gather's source and its three coarser levels
    Pointer mFrame;
    uint mTiles;
    uint mOutput;
    uint mOcclusion;// x mean CoC, y its deviation, z coverage
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

// Less than this much of the kernel is too little to go by: the layer fades out below it.
static const float kSolidWeight = 0.05;

struct Bucket {
    float3 mColor;
    float mWeight;
    float mCoc;       // weighted sum
    float mCocSquared;// weighted sum
};

struct Background {
    float4 mColor;
    float3 mOcclusion;
};

void Add( inout Bucket bucket, float4 source, float weight ) {
    bucket.mColor += source.rgb * weight;
    bucket.mWeight += weight;
    bucket.mCoc += source.a * weight;
    bucket.mCocSquared += source.a * source.a * weight;
}

Background GatherBackground( float2 pixel, float4 tile, DofFrame frame ) {
    float radius = tile.w;
    bool uniform = IsUniformBackground( tile );
    uint mip = GetGatherMip( radius, uniform, frame );
    Background result;

    // Every sample's disk covers the pixel: a plain average.
    if ( uniform ) {
        float3 color = 0.0;

        for ( uint sample = 0; sample < frame.mSampleCount; ++sample ) {
            color += LoadGatherSource( parameters.mSource, pixel - LoadKernelOffset( parameters.mFrame, sample ) * radius, mip ).rgb;
        }

        result.mColor = float4( color / float( frame.mSampleCount ), 1.0 );
        result.mOcclusion = float3( radius, 0.0, 1.0 );
        return result;
    }

    float spacing = GetRingSpacing( frame );
    float softness = max( radius * spacing, 1.0 );
    float sampleArea = radius * radius / float( frame.mSampleCount );
    Bucket gathered = ( Bucket )0;

    // A larger CoC is farther away, and the farther out a ring, the larger the CoC of what reaches
    // it: walking the rings inward visits surfaces roughly from far to near.
    for ( int ring = int( frame.mRingCount ) - 1; ring >= 0; --ring ) {
        float distance = float( ring + 1 ) * spacing * radius;
        float border = distance + 1.5 * spacing * radius;
        uint first = GetRingFirstSample( uint( ring ) );
        uint count = GetRingSampleCount( uint( ring ) );
        float hits = 0.0;
        Bucket current = ( Bucket )0;

        for ( uint index = 0; index < count; ++index ) {
            float4 source = LoadGatherSource( parameters.mSource, pixel - LoadKernelOffset( parameters.mFrame, first + index ) * radius, mip );

            if ( source.a <= 0.0 ) {
                continue;
            }

            float intersection = GetIntersection( source.a, distance, softness );
            float weight = intersection * sampleArea / max( source.a * source.a, 0.25 );

            // What reaches well past this ring belongs with the rings already visited.
            if ( source.a > border ) {
                Add( gathered, source, weight );
            }
            else {
                Add( current, source, weight );
                hits += intersection;
            }
        }

        // The nearer ring covers what is behind it, by how much of it is filled and how much
        // nearer it is.
        float nearer = saturate( gathered.mCoc / max( gathered.mWeight, 1e-5 ) - current.mCoc / max( current.mWeight, 1e-5 ) );
        float kept = 1.0 - saturate( hits / float( count ) ) * nearer;
        gathered.mColor = gathered.mColor * kept + current.mColor;
        gathered.mWeight = gathered.mWeight * kept + current.mWeight;
        gathered.mCoc = gathered.mCoc * kept + current.mCoc;
        gathered.mCocSquared = gathered.mCocSquared * kept + current.mCocSquared;
    }

    float total = max( gathered.mWeight, 1e-5 );
    float coverage = saturate( gathered.mWeight / kSolidWeight );
    float mean = gathered.mCoc / total;
    result.mColor = float4( gathered.mColor / total, 1.0 ) * coverage;
    result.mOcclusion = float3( mean, sqrt( max( gathered.mCocSquared / total - mean * mean, 0.0 ) ), coverage );
    return result;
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
    Background result = ( Background )0;

    if ( 2.0 * tile.w > kDofLayerFadeStart ) {
        result = GatherBackground( float2( thread.xy ), tile, frame );
    }

    dofOutputs[parameters.mOutput][thread.xy] = float4( DofClampColor( result.mColor.rgb ), result.mColor.a );
    dofOutputs[parameters.mOcclusion][thread.xy] = float4( result.mOcclusion, 0.0 );
}
