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

// One mip of a reflection probe's cube: the source cube's radiance convolved with the GGX lobe of
// the mip's roughness ( PrefilterEnvMap, the split-sum prefilter shared with the sky ).

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/ReflectionProbe_Helpers.slang"

struct PrefilterParams {
    uint mCube;
    uint mSampler;
    uint mFace;
    uint mSamples;
    uint mSize;
    float mRoughness;
};

MKT_DECLARE_PUSH_CONSTANT( PrefilterParams, parameters );
MKT_DECLARE_TEXTURE_SRV( TextureCube ) textures;
MKT_DECLARE_SAMPLERS samplers;

#include "base/CubemapPrefilter_Helpers.slang"

[shader( "fragment" )]
float4 main( float2 unusedUV : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    float2 uv = position.xy / float( parameters.mSize );
    float3 direction = normalize( CubeFaceDirection( parameters.mFace, uv ) );

    return float4( PrefilterEnvMap( textures[parameters.mCube], samplers[parameters.mSampler], direction, parameters.mRoughness, parameters.mSamples ), 1.0 );
}
