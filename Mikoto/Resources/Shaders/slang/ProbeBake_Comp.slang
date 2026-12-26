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

// Traces the light around baked probes ( ProbeVolumeBake ), a few rays of some probes each frame. Whole paths,
// as the path tracer has them, without the radiance cache: nobody waits for a bake.

#define MKT_PATH_COMPUTE 1
#define MKT_INLINE_RAY_QUERIES 1
#define MKT_KNOWN_FIRST_HIT 1

#include "base/PathTracing_RayGeneration.slang"
#include "base/AmbientRays.slang"

// CPU layout: RayTracingModule::ProbeBakeFrame.
struct ProbeBakeFrame {
    uint64_t mPositions;
    uint64_t mSums;
    uint mFirstProbe;
    uint mProbeCount;
    uint mRays;      // of each probe, this frame
    uint mRaysBefore;
};

// CPU layout: ProbeBakeSum in ProbeVolumeBake.hh.
struct ProbeBakeSum {
    float4 mColors[3];
    float4 mSky;
    float4 mCounts;
};

static const uint kProbeBakeGroupSize = 64;
static const uint kProbeBakeBounces = 5;
static const uint kProbeBakeSalt = 0x50524f42u;// "PROB"
// The steps of the R2 sequence: rays of all frames together cover the sphere evenly.
// http://extremelearning.com.au/unreasonable-effectiveness-of-quasirandom-sequences/
static const float2 kProbeBakeStep = float2( 0.7548776662466927, 0.5698402909980532 );

[shader( "compute" )]
[numthreads( kProbeBakeGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    ProbeBakeFrame frame = LoadBufferValue<ProbeBakeFrame>( Parameters.mProbeBake, 0 );

    if ( thread.x >= frame.mProbeCount ) {
        return;
    }

    uint probe = frame.mFirstProbe + thread.x;
    float3 position = LoadBufferValue<float4>( frame.mPositions, probe * sizeof( float4 ) ).xyz;
    uint offset = probe * sizeof( ProbeBakeSum );
    ProbeBakeSum sum = ( ProbeBakeSum )0;

    if ( frame.mRaysBefore != 0 ) {
        sum = LoadRWBufferValue<ProbeBakeSum>( frame.mSums, offset );
    }

    gPathPixel = uint2( probe & 0xffffu, probe >> 16 );
    gRadianceCacheMode = kRadianceCacheOff;
    PathSampler random = StartPathSampler( gPathPixel, frame.mRaysBefore, kProbeBakeSalt );
    float2 start = float2( HashToUnitFloat( probe ^ kProbeBakeSalt ), HashToUnitFloat( probe * 7u + 3u ) );
    AmbientMoments found = ( AmbientMoments )0;

    for ( uint ray = 0; ray < frame.mRays; ++ray ) {
        float2 place = frac( start + float( frame.mRaysBefore + ray ) * kProbeBakeStep );
        found.Add( TraceAmbientRay( position, GetSphereDirection( place ), random, kProbeBakeBounces, true ) );
    }

    for ( uint channel = 0; channel < 3; ++channel ) {
        sum.mColors[channel] += found.mColors[channel];
    }

    sum.mSky += found.mSky;
    sum.mCounts += float4( found.mValidity, float( frame.mRays ), 0.0, 0.0 );
    StoreBufferValue( frame.mSums, offset, sum );
}
