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

// A capture view's face into a reflection probe's source cube ( ReflectionProbeWorld ). Each texel's
// direction is projected with the face camera's view-projection to find it in the captured image,
// so the face's orientation in the capture never matters. A direction ( w = 0 ) projects to the
// same x, y and w as the point one unit from the eye along it.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/ReflectionProbe_Helpers.slang"

struct FaceParams {
    PushConstantMatrix4x4 mViewProjection;
    uint mImage;
    uint mSampler;
    uint mFace;
    uint mSize;
};

MKT_DECLARE_PUSH_CONSTANT( FaceParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_SAMPLERS samplers;

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    float2 uv = position.xy / float( parameters.mSize );
    float3 direction = CubeFaceDirection( parameters.mFace, uv );

    float4 clip = mul( parameters.mViewProjection.Load(), float4( direction, 0.0 ) );
    float2 ndc = clip.xy / clip.w;
    float2 source = ndc * float2( 0.5, -0.5 ) + 0.5;

    return float4( textures[parameters.mImage].SampleLevel( samplers[parameters.mSampler], source, 0.0 ).rgb, 1.0 );
}
