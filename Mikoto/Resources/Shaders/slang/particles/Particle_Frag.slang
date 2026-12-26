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
//
// With order-independent transparency ( TransparencyModule ) alpha billboards take
// the grid's stages instead of sorting: occupancy and splat put their coverage into the grid,
// and the accumulate stage adds their colour weighted by coverage times the grid's
// transmittance in front of them ( base/Transparency_Helpers ). Additive billboards draw after
// the resolve, dimmed by the same transmittance, so glass and smoke in front of them hide them.

#pragma once

#include "Particle.slang"
#include "base/MaterialGraph_Helpers.slang"
#include "base/MaterialGraphView.slang"
#include "base/AirLight.slang"
#include "base/BlackBody.slang"
#include "base/Camera_Helpers.slang"
#include "base/Transparency_Helpers.slang"

struct DrawParams {
    Pointer mRecords;
    Pointer mSprites;
    Pointer mList;
    Pointer mCamera;
    uint64_t mAppearance;
    uint mSampler;
    uint mListStride;
    uint mStage;
    uint mIsAdditive;
    uint64_t mLights;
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
    nointerpolation uint mOtherTexture : TEXCOORD8;
    nointerpolation float mFire : TEXCOORD9;
    nointerpolation float3 mLight[6] : TEXCOORD10;
};

struct ParticleOutput {
    float4 mColor : SV_Target0;     // accumulate stage: sum of w C, sum of w
    float4 mEmission : SV_Target1;
    float4 mExtinction : SV_Target2;// accumulate stage only: sum of -ln( 1 - alpha )
};

[shader( "fragment" )]
[earlydepthstencil]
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
        float4 texel = textures[index].Sample( samplers[parameters.mSampler], cellUV );

        // Smoke that holds its light from six sides ( ParticleLight ).
        if ( input.mOtherTexture != kInvalidParticleTextureIndex ) {
            float4 other = textures[NonUniformResourceIndex( input.mOtherTexture )].Sample( samplers[parameters.mSampler], cellUV );
            float3 light = texel.r * input.mLight[0] + texel.g * input.mLight[1] + texel.b * input.mLight[2] +
                           other.r * input.mLight[3] + other.g * input.mLight[4] + other.b * input.mLight[5];
            float3 fire = input.mFire > 0.0 ? input.mFire * other.a * GetBlackBodyColor( lerp( 1000.0, 2400.0, saturate( other.a ) ) ) : float3( 0.0 );
            color = float4( color.rgb * light + fire, color.a * texel.a );
        }
        else {
            color *= texel;
        }
    }
    else {
        // Emitters without a texture keep the soft procedural disc.
        float radius = length( input.mLocal );
        float feather = max( input.mSoftness, fwidth( radius ) );
        color.a *= 1.0f - smoothstep( max( 0.0f, 1.0f - feather ), 1.0f, radius );
    }

    CameraInfo camera = ( ( BufferReference<CameraInfo> )parameters.mCamera )[0];
    MaterialGraphInputs graphInput = GetMaterialGraphInputs( uv, input.mWorldPosition, float3( 0, 0, 1 ), color );
    SetMaterialGraphView( graphInput, camera );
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
    ParticleOutput output = ( ParticleOutput )0;
    bool isDrawn = parameters.mStage != kTransparencyStageOccupancy && parameters.mStage != kTransparencyStageSplat;
    AirLight air = isDrawn ? GetAirLight( camera, input.mPosition.xy / camera.mScreenDimensions.xy, input.mWorldPosition ) : GetClearAir();
    output.mColor = float4( min( color.rgb * max( 1, input.mBloomIntensity ), 60000 ), color.a );
    output.mEmission = float4( min( color.rgb * max( input.mBloomIntensity, 0 ), 60000 ), color.a );

    // Light that is only added has nothing behind it to hide: the air in front dims it and adds nothing twice.
    output.mColor.rgb = parameters.mIsAdditive != 0 ? output.mColor.rgb * air.mTransmittance : ApplyAir( air, output.mColor.rgb );
    output.mEmission.rgb *= air.mTransmittance;

    if ( parameters.mStage == kTransparencyStageShade || parameters.mStage == kParticleStageAfterDepthOfField ) {
        return output;
    }

    TransparencyFrame frame = LoadTransparencyFrame( camera.mTransparency );
    float depth = -mul( camera.mViewMatrix, float4( input.mWorldPosition, 1.0 ) ).z;

    if ( parameters.mStage == kTransparencyStageOccupancy ) {
        TransparencyMarkOccupied( frame, depth );
        return output;
    }

    float3 extinction = TransparencyExtinction( color.a, frame.mChannels > 1 ? color.rgb : float3( 0.0 ) );

    if ( parameters.mStage == kTransparencyStageSplat ) {
        TransparencySplat( frame, input.mPosition.xy, depth, extinction );
        return output;
    }

    if ( TransparencyHidden( frame, input.mPosition.xy, depth ) ) {
        discard;
    }

    // Additive light behind transparency is dimmed by it; the pipeline still adds it.
    if ( parameters.mStage == kParticleStageAdditive ) {
        output.mColor.rgb *= TransparencyTransmittance( frame, input.mPosition.xy, depth );
        output.mEmission.rgb *= TransparencyTransmittance( frame, input.mPosition.xy, depth );
        return output;
    }

    float weight = TransparencyWeight( frame, input.mPosition.xy, depth, color.a );
    TransparencyAccumulation accumulation = TransparencyAccumulate( output.mColor.rgb, weight, extinction, color.a );
    output.mColor = accumulation.mColor;
    output.mEmission = float4( output.mEmission.rgb * weight, 0.0 );
    output.mExtinction = accumulation.mExtinction;
    return output;
}
