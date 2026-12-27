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

// NRD's filtered light times the surface's colors, and the light that needed no filter ( NrdDenoiser ).

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/Nrd_Helpers.slang"

struct Parameters {
    uint4 mInputs;// filtered diffuse, filtered specular, diffuse albedo, specular albedo
    uint mBase;   // the light left as it is; alpha zero: all of this pixel's
    uint mOutput;
    uint mWidth;
    uint mHeight;
    uint mMethod;
    float mLightScale; // the filtered light's
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) images;

[shader( "compute" )]
[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    if ( thread.x >= parameters.mWidth || thread.y >= parameters.mHeight ) {
        return;
    }

    int3 texel = int3( thread.xy, 0 );
    float4 base = textures[parameters.mBase].Load( texel );
    float3 color = base.rgb;

    if ( base.a > 0.5 ) {
        float4 packedDiffuse = textures[parameters.mInputs.x].Load( texel );
        float4 packedSpecular = textures[parameters.mInputs.y].Load( texel );
        bool isReblur = parameters.mMethod == kNrdReblur;
        float3 diffuse = isReblur ? REBLUR_BackEnd_UnpackRadianceAndNormHitDist( packedDiffuse ).rgb : RELAX_BackEnd_UnpackRadiance( packedDiffuse ).rgb;
        float3 specular = isReblur ? REBLUR_BackEnd_UnpackRadianceAndNormHitDist( packedSpecular ).rgb : RELAX_BackEnd_UnpackRadiance( packedSpecular ).rgb;
        float3 diffuseAlbedo = textures[parameters.mInputs.z].Load( texel ).rgb;
        NrdFactors factors = GetNrdFactors( diffuseAlbedo, textures[parameters.mInputs.w].Load( texel ).rgb );

        // Metal has no diffuse light: what NRD brought over from its neighbors stays out.
        float3 filtered = any( diffuseAlbedo > 0.0 ) ? diffuse * factors.mDiffuse : float3( 0.0 );
        filtered += specular * factors.mSpecular;
        color += filtered / parameters.mLightScale;
    }

    images[parameters.mOutput][thread.xy] = float4( max( color, 0.0 ), 1.0 );
}
