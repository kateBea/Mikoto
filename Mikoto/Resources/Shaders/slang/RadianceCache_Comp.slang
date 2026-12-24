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

// The radiance cache's passes ( base/RadianceCache.slang ), after the DLSS RR input's trace and
// before the next frame's, chosen by MKT_RADIANCE_CACHE_PASS:
//
//   update:  one path from a random pixel of every kRadianceCacheUpdateBlock² block ( 4 % of the
//            image, as SHaRC suggests ), through the path tracer itself; it adds the reflected
//            light of its first surfaces to their voxels' sums and ends in the cache past them
//   resolve: one thread per slot blends the frame's mean into the voxel's radiance, frees voxels
//            left unsampled for kRadianceCacheStaleFrames frames, and clears the sums; on a reset
//            frame it clears every slot instead

#define MKT_PATH_COMPUTE 1
#define MKT_INLINE_RAY_QUERIES 1

#include "base/PathTracing_RayGeneration.slang"

#define kRadianceCachePassUpdate 0
#define kRadianceCachePassResolve 1

#ifndef MKT_RADIANCE_CACHE_PASS
#define MKT_RADIANCE_CACHE_PASS kRadianceCachePassUpdate
#endif

static const uint kRadianceCacheUpdateBlock = 5;
static const uint kRadianceCacheUpdateGroupSize = 8;
static const uint kRadianceCacheResolveGroupSize = 256;
static const uint kRadianceCacheUpdateSalt = 0x53484152u;// "SHAR"

RadianceCacheFrame LoadRadianceCachePassFrame() {
    return LoadRadianceCacheFrame( Parameters.mRadianceCache );
}

void UpdateRadianceCache( uint2 block, RadianceCacheFrame frame ) {
    uint2 dimensions = GetPathDimensions();
    uint2 corner = block * kRadianceCacheUpdateBlock;

    if ( any( corner >= dimensions ) ) {
        return;
    }

    // A different pixel of the block each frame, so over time the paths cover the image.
    uint choice = HashGridHash( HashGridHash( block.x + block.y * 65536u ) ^ frame.mFrameIndex );
    uint2 pixel = min( corner + uint2( choice % kRadianceCacheUpdateBlock, ( choice / kRadianceCacheUpdateBlock ) % kRadianceCacheUpdateBlock ), dimensions - 1u );
    gPathPixel = pixel;

    PathSampler random = StartPathSampler( pixel, frame.mFrameIndex, kRadianceCacheUpdateSalt );
    SampledWavelengths lambda = StartWavelengths( random );
    float3 origin;
    float3 direction;
    GenerateCameraRay( pixel, random.Get2D(), origin, direction );

    gRadianceCacheMode = kRadianceCacheUpdate;
    TracePath( origin, direction, random, Parameters.mFrame.z, true, ( PreviousVertex )0, lambda );
}

void ResolveRadianceCache( uint slot, RadianceCacheFrame frame ) {
    if ( slot >= frame.mCapacity ) {
        return;
    }

    uint keyOffset = slot * sizeof( uint );
    uint sumOffset = slot * sizeof( uint4 );
    uint entryOffset = slot * sizeof( RadianceCacheEntry );

    if ( frame.mReset != 0 ) {
        StoreBufferValue( frame.mKeys, keyOffset, 0u );
        StoreBufferValue( frame.mSums, sumOffset, uint4( 0 ) );
        StoreBufferValue( frame.mEntries, entryOffset, ( RadianceCacheEntry )0 );
        return;
    }

    if ( LoadRWBufferValue<uint>( frame.mKeys, keyOffset ) == 0u ) {
        return;
    }

    uint4 sums = LoadRWBufferValue<uint4>( frame.mSums, sumOffset );
    RadianceCacheEntry entry = LoadRWBufferValue<RadianceCacheEntry>( frame.mEntries, entryOffset );
    uint frames = entry.mFrames & kRadianceCacheFrameMask;
    uint stale = entry.mFrames >> kRadianceCacheStaleShift;

    if ( sums.w > 0u ) {
        // A running mean over the last kRadianceCacheMaxFrames frames: each frame's mean weighs
        // 1 / n while the voxel is young, then a fixed 1 / kRadianceCacheMaxFrames.
        float3 mean = float3( sums.xyz ) / ( kRadianceCacheScale * float( sums.w ) );
        frames = min( frames + 1u, kRadianceCacheMaxFrames );
        entry.mRadiance = lerp( entry.mRadiance, mean, 1.0 / float( frames ) );
        stale = 0u;
        StoreBufferValue( frame.mSums, sumOffset, uint4( 0 ) );
    }
    else if ( ++stale > kRadianceCacheStaleFrames ) {
        StoreBufferValue( frame.mKeys, keyOffset, 0u );
        StoreBufferValue( frame.mEntries, entryOffset, ( RadianceCacheEntry )0 );
        return;
    }

    entry.mFrames = frames | ( stale << kRadianceCacheStaleShift );
    StoreBufferValue( frame.mEntries, entryOffset, entry );
}

#if MKT_RADIANCE_CACHE_PASS == kRadianceCachePassUpdate
[shader( "compute" )]
[numthreads( kRadianceCacheUpdateGroupSize, kRadianceCacheUpdateGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    UpdateRadianceCache( thread.xy, LoadRadianceCachePassFrame() );
}
#else
[shader( "compute" )]
[numthreads( kRadianceCacheResolveGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    ResolveRadianceCache( thread.x, LoadRadianceCachePassFrame() );
}
#endif
