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


// Averages the sun's traced visibility over frames ( renderer/SunShadowModule ). One ray per pixel says hit or not; the
// average follows each surface through its motion, and stays within what the neighborhood of this frame says, so that a
// shadow that has moved on leaves nothing behind.
//
//   v = lerp( clamp( v_before, m - k s, m + k s ), v_now, 1 / n )
//
// with the mean m and the deviation s of the pixels around, and n frames gathered.
//
// Output and history: R the visibility, G how wide the edge is in pixels, B the frames gathered, A the distance.

#include "base/Camera_Helpers.slang"
#include "base/DepthSurface.slang"
#include "base/Memory_Helpers.slang"
#include "base/SurfaceMotion.slang"

struct Parameters {
    uint64_t mFrame;
    uint64_t mCamera;
    uint mTraced;
    uint mHistory;
    uint mDepth;
    uint mMeshDistance;
    uint mVisibility;
    uint mHasVisibility;
    uint mOutput;
    uint mHasHistory;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint2> ) visibility;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

static const int kNeighbors = 3;             // on each side
static const float kDeviations = 0.75;
static const float kMostFrames = 24.0;
static const float kSameDistance = 0.03;     // of the distance
static const float kNeighborDistance = 0.05;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    int2 size;
    images[parameters.mOutput].GetDimensions( size.x, size.y );
    int2 pixel = int2( thread.xy );
    if ( any( pixel >= size ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float depth = textures[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
    if ( depth >= 1.0 ) {
        images[parameters.mOutput][pixel] = float4( 1.0, 0.0, 0.0, 0.0 );
        return;
    }

    float3 view = CameraViewFromDepth( camera, GetPixelNdc( pixel, size ), depth );
    float distance = -view.z;

    // What the pixels around it say, and how far away their blockers are.
    float2 now = textures[parameters.mTraced].Load( int3( pixel, 0 ) ).rg;
    float mean = 0.0;
    float square = 0.0;
    float count = 0.0;
    float edge = 0.0;
    float blocked = 0.0;

    for ( int y = -kNeighbors; y <= kNeighbors; ++y ) {
        for ( int x = -kNeighbors; x <= kNeighbors; ++x ) {
            int2 place = clamp( pixel + int2( x, y ), 0, size - 1 );
            float other = CameraDistanceFromDepth( camera, textures[parameters.mDepth].Load( int3( place, 0 ) ).r );
            if ( abs( other - distance ) > distance * kNeighborDistance ) {
                continue;
            }

            float2 traced = textures[parameters.mTraced].Load( int3( place, 0 ) ).rg;
            mean += traced.r;
            square += traced.r * traced.r;
            count += 1.0;
            edge += traced.g;
            blocked += traced.r < 1.0 ? 1.0 : 0.0;
        }
    }

    mean /= count;
    float deviation = sqrt( max( square / count - mean * mean, 0.0 ) );
    edge = blocked > 0.0 ? edge / blocked : 0.0;

    // Where the surface was a frame ago ( TemporalMotion_Comp ).
    float before = 0.0;
    float gathered = 0.0;
    float weight = 0.0;

    TemporalFrame frame = LoadBufferValue<TemporalFrame>( parameters.mFrame, 0 );
    if ( parameters.mHasHistory != 0 && frame.mHasHistory != 0 ) {
        float3 relative = mul( transpose( ( float3x3 )camera.mViewMatrix ), view );
        float3 previous = relative + frame.mCameraStep.xyz;
        float meshDistance = textures[parameters.mMeshDistance].Load( int3( pixel, 0 ) ).r;

        if ( parameters.mHasVisibility != 0 && IsMeshInFront( camera, distance, meshDistance ) ) {
            uint2 visible = visibility[parameters.mVisibility].Load( int3( pixel, 0 ) );
            if ( !IsVisibilityForeign( visible ) ) {
                previous += GetMeshStep( frame, UnpackVisibility( visible ), relative + camera.mViewPosition.xyz );
            }
        }

        float4 clip = mul( frame.mPreviousTurnedViewProjection, float4( previous, 1.0 ) );
        float expected = camera.mProjection[3][3] != 0.0 ? distance : clip.w;
        float2 corner = ( clip.xy / max( abs( clip.w ), 1e-6 ) * float2( 0.5, -0.5 ) + 0.5 ) * float2( size ) - 0.5;
        float2 share = corner - floor( corner );

        for ( int y = 0; y < 2 && clip.w > 0.0; ++y ) {
            for ( int x = 0; x < 2; ++x ) {
                int2 place = int2( floor( corner ) ) + int2( x, y );
                if ( any( place < 0 ) || any( place >= size ) ) {
                    continue;
                }

                float4 kept = textures[parameters.mHistory].Load( int3( place, 0 ) );
                if ( abs( kept.a - expected ) > expected * kSameDistance ) {
                    continue;
                }

                float part = ( x == 0 ? 1.0 - share.x : share.x ) * ( y == 0 ? 1.0 - share.y : share.y );
                before += part * kept.r;
                gathered += part * kept.b;
                weight += part;
            }
        }
    }

    static const float kSmallestWeight = 1e-3;
    bool isKnown = weight > kSmallestWeight;
    before = isKnown ? clamp( before / weight, mean - kDeviations * deviation, mean + kDeviations * deviation ) : 0.0;
    gathered = isKnown ? min( gathered / weight + 1.0, kMostFrames ) : 1.0;

    images[parameters.mOutput][pixel] = float4( isKnown ? lerp( before, now.r, 1.0 / gathered ) : mean, edge, gathered, distance );
}
