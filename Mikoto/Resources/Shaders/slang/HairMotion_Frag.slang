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

// Where the strands were on the last frame's screen, over what the camera's motion said of them ( TemporalMotion_Comp ).
// Drawn where the hair wrote depth.

#include "base/HairRaster_Helpers.slang"
#include "base/Temporal_Helpers.slang"

[shader( "fragment" )]
[earlydepthstencil]
float4 main( HairVaryings input ) : SV_Target0 {
    TemporalFrame frame = LoadBufferValue<TemporalFrame>( parameters.mTemporal, 0 );
    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    float3 previous = input.mWorld - camera.mViewPosition.xyz + frame.mCameraStep.xyz + input.mStep;
    float4 clip = mul( frame.mPreviousTurnedViewProjection, float4( previous, 1.0 ) );
    float2 ndc = clip.xy / max( abs( clip.w ), 1e-6 );
    float2 uv = ( input.mPosition.xy - frame.mFilmShift ) / float2( frame.mSize );
    float2 motion = clip.w > 0.0 ? float2( ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5 ) - uv : float2( 2.0 );
    float distance = camera.mProjection[3][3] != 0.0 ? -mul( camera.mViewMatrix, float4( input.mWorld, 1.0 ) ).z : clip.w;
    return float4( motion, min( distance, kTemporalSkyDistance ), 0.0 );
}
