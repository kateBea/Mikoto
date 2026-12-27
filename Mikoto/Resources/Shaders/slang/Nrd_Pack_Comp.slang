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

// The denoisers' frame in NRD's own packing ( NrdDenoiser ). Pixels that are not filtered get a depth
// past NRD's range.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/Nrd_Helpers.slang"

struct Parameters {
    uint4 mSignals;  // diffuse light, specular light, unfiltered light, normal and roughness
    uint4 mGuides;   // diffuse albedo, specular albedo, depth, motion
    uint4 mOutputs;  // diffuse, specular, normal and roughness, depth
    uint mOutputMotion;
    uint mMethod;
    uint mWidth;
    uint mHeight;
    float mLightScale;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

static const float kNrdSkippedDepth = 1000000.0;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mWidth || thread.y >= parameters.mHeight ) {
        return;
    }

    int3 texel = int3( thread.xy, 0 );
    float4 diffuse = textures[parameters.mSignals.x].Load( texel );
    float4 specular = textures[parameters.mSignals.y].Load( texel );
    bool isFiltered = textures[parameters.mSignals.z].Load( texel ).a > 0.5;
    float4 normalRoughness = textures[parameters.mSignals.w].Load( texel );
    NrdFactors factors = GetNrdFactors( textures[parameters.mGuides.x].Load( texel ).rgb, textures[parameters.mGuides.y].Load( texel ).rgb );

    // The view looks down its negative z axis.
    float depth = textures[parameters.mGuides.z].Load( texel ).x;
    float viewZ = isFiltered ? -depth : -kNrdSkippedDepth;

    // NRD's motion ends in the change of view z.
    float3 motion = textures[parameters.mGuides.w].Load( texel ).xyz;

    float3 diffuseLight = diffuse.rgb / factors.mDiffuse * parameters.mLightScale;
    float3 specularLight = specular.rgb / factors.mSpecular * parameters.mLightScale;
    float4 packedDiffuse;
    float4 packedSpecular;

    if ( parameters.mMethod == kNrdReblur ) {
        packedDiffuse = REBLUR_FrontEnd_PackRadianceAndNormHitDist( diffuseLight,
            REBLUR_FrontEnd_GetNormHitDist( diffuse.a, viewZ, kNrdHitDistanceParameters, 1.0 ), true );
        packedSpecular = REBLUR_FrontEnd_PackRadianceAndNormHitDist( specularLight,
            REBLUR_FrontEnd_GetNormHitDist( specular.a, viewZ, kNrdHitDistanceParameters, normalRoughness.w ), true );
    }
    else {
        packedDiffuse = RELAX_FrontEnd_PackRadianceAndHitDist( diffuseLight, diffuse.a, true );
        packedSpecular = RELAX_FrontEnd_PackRadianceAndHitDist( specularLight, specular.a, true );
    }

    images[parameters.mOutputs.x][thread.xy] = packedDiffuse;
    images[parameters.mOutputs.y][thread.xy] = packedSpecular;
    images[parameters.mOutputs.z][thread.xy] = NRD_FrontEnd_PackNormalAndRoughness( normalRoughness.xyz, normalRoughness.w, 0 );
    images[parameters.mOutputs.w][thread.xy] = float4( viewZ, 0.0, 0.0, 0.0 );
    images[parameters.mOutputMotion][thread.xy] = float4( motion.xy, -motion.z, 0.0 );
}
