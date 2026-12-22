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

// The scene's depth moved back by the gap an occluder needs ( GetOccluderGap ), so that outlined
// actors drawn against it are only hidden by what is really in front of them.

#pragma once

#include "base/Camera_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/Outline_Helpers.slang"

// Matches OutlineModule::RegisterVisibleActors.
struct DrawParams {
    Pointer mCamera;
    uint mSceneDepth;
    uint mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float> ) depths;

[shader( "fragment" )]
float main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Depth {
    float depth = depths[parameters.mSceneDepth].Load( int3( int2( position.xy ), 0 ) );

    // The background hides nothing.
    if ( depth >= 1.0f ) {
        return 1.0f;
    }

    // Move the point away from the eye along the view axis, z' = z ( d + gap ) / d, and project
    // it again; its depth depends on z alone.
    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCamera )[0];
    float viewZ = CameraViewFromDepth( camera, float2( 0.0f ), depth ).z;
    float distance = max( abs( viewZ ), kCameraMinPullDistance );
    float4 clip = mul( camera.mProjection, float4( 0.0f, 0.0f, viewZ * ( distance + GetOccluderGap( distance ) ) / distance, 1.0f ) );
    return saturate( clip.z / clip.w );
}
