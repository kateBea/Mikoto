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


// Rays from the surface behind each pixel to a point on the sun's disk: hit or not, and how far away. Nothing is shaded.
// SunShadowAccumulate_Comp and SunShadowFinish_Comp make a smooth shadow of it.

#define MKT_PATH_COMPUTE 1
#define MKT_INLINE_RAY_QUERIES 1
#define MKT_KNOWN_FIRST_HIT 1

#include "base/PathTracing_RayGeneration.slang"
#include "base/DepthSurface.slang"
#include "base/SunShadowRays.slang"

static const uint kSunShadowGroupSize = 8;
static const uint kSunShadowSalt = 0x53554e53u;// "SUNS"

// The picture's surface may be a simplified mesh that lies under the traced one: a ray starts this many pixels off it.
static const float kRayOffsetPixels = 1.5;
static const float kRayOffsetMeters = 0.001;

[shader( "compute" )]
[numthreads( kSunShadowGroupSize, kSunShadowGroupSize, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    SunShadowRayFrame frame = LoadBufferValue<SunShadowRayFrame>( Parameters.mSunShadow, 0 );
    if ( any( thread.xy >= frame.mSize ) ) {
        return;
    }

    gPathPixel = thread.xy;
    CameraInfo camera = LoadBufferValue<CameraInfo>( frame.mCamera, 0 );
    DepthSurface surface = LoadDepthSurface( RayTextures[frame.mDepth], RayTextures[frame.mMeshDistance], int2( thread.xy ), int2( frame.mSize ), camera );
    float pixelsPerMeter = GetPixelsPerMeter( camera, surface.mDistance );
    PathSampler random = StartPathSampler( thread.xy, frame.mFrame, kSunShadowSalt );

    for ( uint index = 0; index < frame.mCount; ++index ) {
        SunShadowRay sun = frame.mSuns[index];

        // What faces away from the sun gets no light from it anyway.
        if ( surface.mIsSky || dot( surface.mNormal, sun.mToLight ) <= 0.0 ) {
            RayImages[sun.mOutput][thread.xy] = float4( surface.mIsSky ? 1.0 : 0.0, 0.0, 0.0, 0.0 );
            continue;
        }

        float3 origin = surface.mWorld + surface.mNormal * ( kRayOffsetMeters + kRayOffsetPixels / pixelsPerMeter );
        float lit = 0.0;
        float distance = 0.0;

        for ( uint ray = 0; ray < frame.mSamples; ++ray ) {
            float2 sample = random.Get2D();
            float radius = sun.mTangent * sqrt( sample.x );
            float3 direction = ToWorld( normalize( float3( radius * cos( kTwoPi * sample.y ), radius * sin( kTwoPi * sample.y ), 1.0 ) ), sun.mToLight );
            RayObstacles obstacles = FindObstacles( origin, direction, RAY_MAX_DISTANCE, random );

            if ( obstacles.mIsBlocked || obstacles.mCrossesVolume ) {
                distance += obstacles.mDistance;
            }
            else {
                lit += 1.0;
            }
        }

        float blocked = float( frame.mSamples ) - lit;
        float edge = blocked > 0.0 ? distance / blocked * sun.mTangent * pixelsPerMeter : 0.0;
        RayImages[sun.mOutput][thread.xy] = float4( lit / float( frame.mSamples ), edge, 0.0, 0.0 );
    }
}
