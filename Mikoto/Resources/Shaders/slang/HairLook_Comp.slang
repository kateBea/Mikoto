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

// What each point of a groom's strands looks like, from its material: its color and roughness, their textures at the
// strand's root, and its graph, which knows where on the strand it is. Worked out once and only when something about
// the material changes; the raster strands, the cards and the path tracer read the same.

#include "base/Base.slang"
#include "base/Hair_Types.slang"
#include "base/Material_Helpers.slang"
#include "base/MaterialGraph_Helpers.slang"

struct HairLookParameters {
    uint64_t mPositions;
    uint64_t mStrands;
    uint64_t mGrooms;
    uint64_t mMaterials;
    uint64_t mLooks;
    uint mGroom;
    uint mCount;
    uint mDispatchWidth;
    uint mSampler;
    float mTime;
    uint mPadding;
};
MKT_DECLARE_PUSH_CONSTANT( HairLookParameters, parameters );

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) lookTextures;
MKT_DECLARE_SAMPLERS lookSamplers;

static const float kLeastReflectance = 1e-4;

// sigma_a whose multiple scattering reaches a color ( Chiang et al. 2016, equation 9 ), as HairWorld.cc has it.
float3 GetHairAbsorption( float3 color, float betaN ) {
    float b = betaN;
    float denominator = 5.969 - 0.215 * b + 2.532 * b * b - 10.73 * b * b * b + 5.574 * b * b * b * b + 0.245 * b * b * b * b * b;
    float3 root = log( max( color, kLeastReflectance ) ) / denominator;
    return root * root;
}

[shader( "compute" )]
[numthreads( kHairGroupSize, 1, 1 )]
void main( uint3 thread : SV_DispatchThreadID ) {
    uint index = HairDispatchIndex( thread, parameters.mDispatchWidth );

    if ( index >= parameters.mCount ) {
        return;
    }

    HairGroomRecord groom = LoadHairGroom( parameters.mGrooms, parameters.mGroom );
    uint points = groom.mLayout.z;
    uint place = groom.mLayout.w + index;
    HairLook look = GetGroomLook( groom );

    if ( groom.mMaterial.x != kHairNoMaterial ) {
        HairStrandRecord strand = LoadHairStrand( parameters.mStrands, groom.mLayout.x + index / points );
        MaterialParameters material = LoadMaterial( parameters.mMaterials, groom.mMaterial.x );
        SamplerState sampler = lookSamplers[parameters.mSampler];
        float2 uv = strand.mRootUv * material.mUvTransform.xy + material.mUvTransform.zw;
        float3 color = material.mBaseColorWeight.rgb * material.mBaseColorWeight.w;
        float roughness = material.mSurface.y;
        int colors = GetMaterialTexture( material, MaterialMapBaseColor );

        if ( colors >= 0 ) {
            float3 texel = lookTextures[NonUniformResourceIndex( colors )].SampleLevel( sampler, uv, 0.0 ).rgb;
            bool isLinear = ( material.mLinearMaps & ( 1u << MaterialMapBaseColor ) ) != 0;
            color *= isLinear ? texel : pow( texel, 2.2 );
        }

        if ( HasMaterialFeature( material, MaterialFeatureGraph ) ) {
            float3 position = LoadBufferValue<float4>( parameters.mPositions, place * sizeof( float4 ) ).xyz;
            MaterialGraphInputs input = GetMaterialGraphInputs( uv, position, float3( 0.0, 1.0, 0.0 ), float4( 1.0 ) );
            input.mStrand = float3( float( index % points ) / float( points - 1 ), strand.mRandom, strand.mLength );
            input.mTime = parameters.mTime;
            MaterialGraphResult graph = EvaluateMaterialGraph( LoadMaterialGraph( material ), input, sampler, GraphColor | GraphRoughness );
            graph.mMask &= material.mGraphOutputs;
            color = ( graph.mMask & GraphColor ) != 0 ? graph.mColorOpacity.rgb : color;
            roughness = ( graph.mMask & GraphRoughness ) != 0 ? graph.mSurface.y : roughness;
        }

        look.mColor = exp( -4.0 * GetHairAbsorption( saturate( color ), look.mAzimuthalRoughness ) );
        look.mLongitudinalRoughness = saturate( roughness );
    }

    StoreBufferValue<uint2>( parameters.mLooks, place * sizeof( uint2 ), PackHairLook( look ) );
}
