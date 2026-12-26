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

// Fills one box of the live volume of light around the camera ( base/AmbientLight ): every cell sends a few rays
// out, sees what the radiance cache knows where they land, and blends that into what it gathered before.

#define MKT_PATH_COMPUTE 1
#define MKT_INLINE_RAY_QUERIES 1
#define MKT_KNOWN_FIRST_HIT 1

#include "base/PathTracing_RayGeneration.slang"
#include "base/AmbientLight.slang"
#include "base/AmbientRays.slang"

MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float4> ) ambientImages;

static const uint kAmbientGroupSize = 4;
static const uint kAmbientRays = 2;
// A cell that has just come into the box starts with more.
static const uint kAmbientFirstRays = 16;
static const float kAmbientMaxUpdates = 32.0;
static const uint kAmbientSalt = 0x414d4249u;// "AMBI"

[shader( "compute" )]
[numthreads( kAmbientGroupSize, kAmbientGroupSize, kAmbientGroupSize )]
void main( uint3 thread : SV_DispatchThreadID ) {
    AmbientLightFrame frame = LoadBufferValue<AmbientLightFrame>( Parameters.mAmbientLight, 0 );
    AmbientCascade cascade = frame.mCascades[frame.mUpdatedCascade];
    int3 cell = cascade.mOrigin + int3( thread );
    // A cell keeps its place in the textures as long as it is in the box.
    uint3 texel = uint3( cell & int( kAmbientCells - 1 ) );
    bool isNew = cascade.mIsFilled == 0 || any( cell < cascade.mPreviousOrigin ) || any( cell >= cascade.mPreviousOrigin + int( kAmbientCells ) );

    gPathPixel = thread.xy;
    gRadianceCacheMode = GetFrameRadianceCacheMode();
    PathSampler random = StartPathSampler( uint2( thread.x + thread.z * kAmbientCells, thread.y ), frame.mFrameIndex, kAmbientSalt );

    // Where in the cell rays leave changes, so that a thin wall through it counts by its share.
    float3 position = ( float3( cell ) + float3( random.Get2D(), random.Get1D() ) ) * cascade.mCellSize;
    float2 updates = isNew ? float2( 0.0 ) : ambientImages[cascade.mImages.w][texel].xy;
    uint rays = isNew ? kAmbientFirstRays : kAmbientRays;
    AmbientMoments found = ( AmbientMoments )0;

    for ( uint ray = 0; ray < rays; ++ray ) {
        found.Add( TraceAmbientRay( position, GetSphereDirection( random.Get2D() ), random, 1, false ) );
    }

    found.Scale( 1.0 / float( rays ) );

    float count = min( updates.y + 1.0, kAmbientMaxUpdates );
    float blend = 1.0 / count;

    for ( uint channel = 0; channel < 3; ++channel ) {
        float4 before = isNew ? float4( 0.0 ) : ambientImages[cascade.mImages[channel]][texel];
        ambientImages[cascade.mImages[channel]][texel] = lerp( before, found.mColors[channel], blend );
    }

    ambientImages[cascade.mImages.w][texel] = float4( lerp( updates.x, found.mValidity, blend ), count, 0.0, 0.0 );
}
