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

// Evaluates particle texture coverage ( a flipbook cell when the sprite has several ), the
// soft procedural disc for untextured emitters, the material graph and emissive bloom. The
// output is straight alpha: the alpha pipeline blends SRC_ALPHA / ONE_MINUS_SRC_ALPHA and the
// additive one SRC_ALPHA / ONE.

#pragma once

#include "base/Particle.slang"
#include "base/MaterialGraph_Helpers.slang"

struct DrawParams {
    Pointer mRecords;
    Pointer mSprites;
    Pointer mList;
    Pointer mCamera;
    uint64_t mAppearance;
    uint mSampler;
    uint mListStride;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D )
textures;
MKT_DECLARE_SAMPLERS samplers;

struct FSInput {
    float4 mPosition : SV_Position;
    float2 mLocal : TEXCOORD0;
    float4 mColor : COLOR0;
    nointerpolation float mSoftness : TEXCOORD1;
    nointerpolation uint mTextureIndex : TEXCOORD2;
    nointerpolation float mBloomIntensity : TEXCOORD3;
    nointerpolation uint mGraphIndex : TEXCOORD4;
    nointerpolation float mAge : TEXCOORD5;
    float3 mWorldPosition : TEXCOORD6;
    nointerpolation uint3 mFlipbook : TEXCOORD7;
};

struct ParticleOutput {
    float4 mColor : SV_Target0;
    float4 mEmission : SV_Target1;
};

[shader( "fragment" )]
ParticleOutput main( FSInput input ) {
    float4 color = input.mColor;
    float2 uv = input.mLocal * float2( 0.5f, -0.5f ) + 0.5f;

    if ( input.mTextureIndex != kInvalidParticleTextureIndex ) {
        // Cells run left to right, then top to bottom.
        uint columns = max( input.mFlipbook.x, 1u );
        uint rows = max( input.mFlipbook.y, 1u );
        float2 cell = float2( input.mFlipbook.z % columns, input.mFlipbook.z / columns );
        float2 cellUV = ( uv + cell ) / float2( columns, rows );

        const uint index = NonUniformResourceIndex( input.mTextureIndex );
        color *= textures[index].Sample( samplers[parameters.mSampler], cellUV );
    }
    else {
        // Emitters without a texture keep the soft procedural disc.
        float radius = length( input.mLocal );
        float feather = max( input.mSoftness, fwidth( radius ) );
        color.a *= 1.0f - smoothstep( max( 0.0f, 1.0f - feather ), 1.0f, radius );
    }

    MaterialGraphInputs graphInput = GetMaterialGraphInputs( uv, input.mWorldPosition, float3( 0, 0, 1 ), color );
    graphInput.mParticleAge = input.mAge;
    graphInput.mUvDx = ddx( uv );
    graphInput.mUvDy = ddy( uv );
    MaterialGraphBinding graph = ( ( BufferReference<MaterialGraphBinding> )parameters.mAppearance )[input.mGraphIndex];
    MaterialGraphResult graphResult = EvaluateMaterialGraph( graph, graphInput, samplers[parameters.mSampler] );
    color = ApplyMaterialGraphColor( color, graphResult );

    if ( color.a <= 0.001f ) {
        discard;
    }

    // Feed the HDR bloom chain. The same emission also brightens the visible core, so
    // whole-image bloom sees the same radiance; alpha is the billboard and fade mask.
    ParticleOutput output;
    output.mColor = float4( min( color.rgb * max( 1, input.mBloomIntensity ), 60000 ), color.a );
    output.mEmission = float4( min( color.rgb * max( input.mBloomIntensity, 0 ), 60000 ), color.a );
    return output;
}
