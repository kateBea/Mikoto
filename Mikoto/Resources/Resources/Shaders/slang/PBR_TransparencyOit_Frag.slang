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

// Blended meshes with order-independent transparency ( TransparencyModule ). The surface is
// shaded exactly as in the sorted transparent pass ( PBR_Shading_Frag ); instead of blending
// over the scene, it adds its weighted colour and extinction to the accumulation targets
// ( base/Transparency_Helpers ), weighted by its coverage and the grid's transmittance in front
// of it. Fragments behind transparency that lets nothing through are skipped.

#define MKT_PBR_ORDER_INDEPENDENT

#include "PBR_Shading_Frag.slang"
#include "base/Transparency_Helpers.slang"

struct OrderIndependentOutput {
    float4 mColor : SV_Target0;
    float4 mExtinction : SV_Target1;
};

[shader( "fragment" )]
OrderIndependentOutput main( FSInput input ) {
    PbrSurfaceDerivatives derivatives;
    derivatives.mUv0Dx = ddx( input.mTexCoord0 );
    derivatives.mUv0Dy = ddy( input.mTexCoord0 );
    derivatives.mUv1Dx = ddx( input.mTexCoord1 );
    derivatives.mUv1Dy = ddy( input.mTexCoord1 );
    derivatives.mWorldDx = ddx( input.mFragmentWorldPos );
    derivatives.mWorldDy = ddy( input.mFragmentWorldPos );
    derivatives.mNormalDx = ddx( normalize( input.mNormal ) );
    derivatives.mNormalDy = ddy( normalize( input.mNormal ) );

    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCameraPtr )[0];
    TransparencyFrame frame = LoadTransparencyFrame( camera.mTransparency );
    float depth = -input.mFragmentViewPos.z;

    if ( TransparencyHidden( frame, input.mScreenPos.xy, depth ) ) {
        discard;
    }

    FSOutput shaded;

    if ( !ShadePbrSurface( input, derivatives, shaded ) ) {
        discard;
    }

    // The same filter colour the splat stage used ( TransparencySplat_Frag ).
    float alpha = shaded.mColor.a;
    float3 filter = 0.0;

    if ( frame.mChannels > 1 ) {
        MaterialParameters material = ( ( BufferReference<MaterialParameters> )parameters.mMaterialsPtr )[input.mMaterialIndex];
        int textureIndex = MaterialAlphaTexture( material );
        float4 texel = textureIndex == INVALID_TEXTURE_INDEX
            ? float4( 1.0 )
            : textures2D[NonUniformResourceIndex( textureIndex )].Sample( samplers[parameters.mSamplerBasicID],
                  MaterialAlphaUV( material, input.mTexCoord0, input.mTexCoord1 ) );
        float4 factor = material.mWorkflow == PBR_WORKFLOW_SPECULAR_GLOSSINESS ? material.mDiffuseFactor : material.mBaseColorFactor;
        filter = factor.rgb * texel.rgb;
    }

    float weight = TransparencyWeight( frame, input.mScreenPos.xy, depth, alpha );
    TransparencyAccumulation accumulation = TransparencyAccumulate( shaded.mColor.rgb, weight, TransparencyExtinction( alpha, filter ), alpha );

    OrderIndependentOutput output;
    output.mColor = accumulation.mColor;
    output.mExtinction = accumulation.mExtinction;
    return output;
}
