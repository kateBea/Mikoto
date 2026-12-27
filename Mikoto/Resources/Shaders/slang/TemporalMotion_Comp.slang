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

// Where each pixel's surface was on the last frame's screen, less where it is now ( renderer/TemporalModule ).
//
//   m = uv( P' R' ( x + s + d ) ) - uv( x )
//
// x is the point relative to the camera, s the camera's step, d how far the surface itself moved, and
// P' R' the last frame's projection and rotation. d comes from the visibility buffer: an instance's last
// transform, last wind and, for skinned and simulated meshes, last vertices. Everything else on screen
// ( terrain, grass, hair, water ) counts as still.

#include "base/Animation_Helpers.slang"
#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Geometry_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/SurfaceGuides.slang"
#include "base/SurfaceMotion.slang"
#include "base/Temporal_Helpers.slang"
#include "base/VisibilityBuffer_Helpers.slang"

struct MotionParameters {
    Pointer mFrame;
    Pointer mCamera;
    uint mDepth;
    uint mMeshDistance;// GBuffer_Distance
    uint mVisibility;
    uint mHasVisibility;
    uint mMotion;  // xy the motion in uv, z the distance it had, 0 for the sky
    uint mDistance;// this frame's, of whatever is in front
};
MKT_DECLARE_PUSH_CONSTANT( MotionParameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint2> ) visibility;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    TemporalFrame frame = LoadBufferValue<TemporalFrame>( parameters.mFrame, 0 );
    uint2 pixel = thread.xy;
    if ( any( pixel >= frame.mSize ) ) {
        return;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float depth = textures[parameters.mDepth].Load( int3( pixel, 0 ) ).r;
    float2 center = float2( pixel ) + 0.5;
    float2 ndc = float2( center.x / float( frame.mSize.x ) * 2.0 - 1.0, 1.0 - center.y / float( frame.mSize.y ) * 2.0 );
    float3 view = CameraViewFromDepth( camera, ndc, depth );
    float3x3 rotation = float3x3( camera.mViewMatrix[0].xyz, camera.mViewMatrix[1].xyz, camera.mViewMatrix[2].xyz );
    float3 relative = mul( transpose( rotation ), view );

    bool isSky = depth >= 1.0;
    float distance = -view.z;

    // The sky turns with the camera and doesn't come closer.
    float3 previous = relative;
    if ( !isSky ) {
        previous += frame.mCameraStep.xyz;

        float meshDistance = textures[parameters.mMeshDistance].Load( int3( pixel, 0 ) ).r;
        if ( parameters.mHasVisibility != 0 && IsMeshInFront( camera, distance, meshDistance ) ) {
            uint2 visible = visibility[parameters.mVisibility].Load( int3( pixel, 0 ) );

            // The ground and far cards are no meshes, and stand still.
            if ( !IsVisibilityForeign( visible ) ) {
                previous += GetMeshStep( frame, UnpackVisibility( visible ), relative + camera.mViewPosition.xyz );
            }
        }
    }

    float4 clip = mul( frame.mPreviousTurnedViewProjection, float4( previous, 1.0 ) );
    float2 previousNdc = clip.xy / max( abs( clip.w ), 1e-6 );
    float2 previousUv = float2( previousNdc.x * 0.5 + 0.5, 0.5 - previousNdc.y * 0.5 );
    float2 uv = ( center - frame.mFilmShift ) / float2( frame.mSize );

    // Behind the last camera: nowhere on its screen.
    float2 motion = clip.w > 0.0 ? previousUv - uv : float2( 2.0 );
    float previousDistance = camera.mProjection[3][3] != 0.0 ? distance : clip.w;
    images[parameters.mMotion][pixel] = float4( motion, isSky ? 0.0 : min( previousDistance, kTemporalSkyDistance ), 0.0 );
    images[parameters.mDistance][pixel] = float4( isSky ? 0.0 : distance );
}
