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

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/MaterialGraph_Helpers.slang"
#include "base/Camera_Helpers.slang"
#include "base/ChromaticAberration_Helpers.slang"
#include "base/ColorGradient_Helpers.slang"
#include "base/ColorGrading_Helpers.slang"
#include "base/FilmGrain_Helpers.slang"
#include "base/LensDistortion_Helpers.slang"
#include "base/SurfaceGuides.slang"

struct PostProcessMaterialData {
    float4 mTintColor;
    float mContrast;
    float mSaturation;
    uint mStage;
    uint mPadding;
    ColorGradientSettings mGradient;
    ColorCorrectionData mCorrection;
    ColorGradingData mGrading;
    FilmGrainData mGrain;
    LensDistortionData mLens;
    float4 mBlend;
    MaterialGraphBinding mGraph;
};

struct DrawParams {
    Pointer mMaterials;
    uint mSceneImage;
    uint mSampler;
    uint mMaterialCount;
    uint mStage;
    float mElapsedSeconds;
    uint mPadding;
    float2 mChromaticAberration;// x the fringe's width at a corner ( percent of the half-diagonal ), y its start offset
    Pointer mCamera;
    uint mDepth;
    uint mHasDepth;
    uint mNormal;
    uint mHasNormal;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_SAMPLERS samplers;

// The stage's input as the material's lens sees it ( ChromaticAberration_Helpers.slang ).
struct PostProcessSource : IChromaticAberrationSource {
    Texture2D mImage;
    SamplerState mSampler;

    float3 Sample( float2 uv ) {
        return mImage.SampleLevel( mSampler, uv, 0 ).rgb;
    }
};

float4 EvaluatePostProcessMaterial( float4 color, PostProcessMaterialData material,
    float2 uv, float2 pixel, float depth, float3 normal ) {
    color.rgb = ApplyColorCorrection( color.rgb, material.mCorrection );
    color.rgb = ApplyColorGrading( color.rgb, material.mGrading );
    // Preserve the existing legacy material adjustment independently of the new
    // calibrated correction/creative grading groups, including old asset files.
    float luminance = GetLuminance( color.rgb );
    float3 saturated = lerp( luminance.xxx, color.rgb, material.mSaturation );
    float3 legacy = max( ( saturated - 0.5 ) * material.mContrast + 0.5, 0.0 ) * material.mTintColor.rgb;
    color.rgb = lerp( color.rgb, legacy, material.mTintColor.a );
    float coordinate = GetColorGradientCoordinate( material.mGradient, uv, 0.0, 0.0, 0.0,
        depth, GetLuminance( color.rgb ) );
    color = ApplyColorGradient( color, material.mGradient, coordinate );
    color.rgb = ApplyBooleanFilmGrain( color.rgb, pixel, parameters.mElapsedSeconds, material.mGrain );
    MaterialGraphInputs graphInput = GetMaterialGraphInputs( uv, float3( 0 ), normal, color );
    graphInput.mDepth = depth;
    graphInput.mUvDx = ddx( uv );
    graphInput.mUvDy = ddy( uv );
    return ApplyMaterialGraphColor( color, EvaluateMaterialGraph( material.mGraph, graphInput, samplers[parameters.mSampler] ) );
}

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    Texture2D source = textures[parameters.mSceneImage];
    SamplerState sampler = samplers[parameters.mSampler];
    BufferReference<PostProcessMaterialData> materials = ( BufferReference<PostProcessMaterialData> )parameters.mMaterials;
    float2 sampleUv = uv;
    // Blend UV displacements, not model coefficients: artistic and calibrated
    // lenses can overlap without interpolating their discrete model selection.
    // Scene order and priority-resolved volume coverage remain unchanged.
    float2 sceneUv = uv;
    float2 volumeUv = 0.0;
    float volumeCoverage = 0.0;
    bool hasSceneLens = false;
    bool isLensValid = true;
    for ( uint index = 0; index < parameters.mMaterialCount; ++index ) {
        PostProcessMaterialData material = materials[index];
        if ( material.mBlend.y == 0 ) {
            if ( material.mLens.mCoefficients.w != 0 && !hasSceneLens ) {
                isLensValid = GetLensDistortionUv( uv, material.mLens, sceneUv );
                hasSceneLens = true;
            }
        }
        else {
            float2 mappedUv;
            bool isVolumeLensValid = GetLensDistortionUv( uv, material.mLens, mappedUv );
            float weight = material.mBlend.x;
            volumeUv += mappedUv * weight;
            volumeCoverage += weight;
            if ( weight > 0.0 && !isVolumeLensValid ) {
                return float4( 0.0, 0.0, 0.0, 1.0 );
            }
        }
    }
    float sceneWeight = max( 0.0, 1.0 - volumeCoverage );
    sampleUv = sceneUv * sceneWeight + volumeUv;
    if ( ( sceneWeight > 0.0 && !isLensValid ) || any( sampleUv < 0.0 ) || any( sampleUv > 1.0 ) ) {
        return float4( 0.0, 0.0, 0.0, 1.0 );
    }
    float4 color = source.SampleLevel( sampler, sampleUv, 0 );
    if ( parameters.mChromaticAberration.x > 0.0 ) {
        uint width;
        uint height;
        source.GetDimensions( width, height );
        PostProcessSource lens;
        lens.mImage = source;
        lens.mSampler = sampler;
        color.rgb = SampleChromaticAberration( lens, sampleUv, float2( width, height ), parameters.mChromaticAberration.x, parameters.mChromaticAberration.y );
    }
    float depth = 0.0;
    if ( parameters.mHasDepth != 0 ) {
        float hardwareDepth = textures[parameters.mDepth].SampleLevel( sampler, sampleUv, 0 ).r;
        CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
        float2 clip = sampleUv * float2( 2, -2 ) + float2( -1, 1 );
        float4 view = mul( camera.mInverseProjection, float4( clip, hardwareDepth, 1.0 ) );
        depth = abs( view.z / view.w );
    }
    // Preserve the ungraded input for volume overrides. A scene component can
    // also supply a volume's material without being disabled globally or applied
    // twice inside the volume. Both paths evaluate in the same color space.
    float3 normal = float3( 0, 0, 1 );
    if ( parameters.mHasNormal != 0 ) {
        uint width;
        uint height;
        textures[parameters.mNormal].GetDimensions( width, height );
        int2 pixel = min( int2( sampleUv * float2( width, height ) ), int2( width, height ) - 1 );
        float4 texel = textures[parameters.mNormal].Load( int3( pixel, 0 ) );
        normal = texel.a > 0.0 ? DecodeGuideNormal( texel ) : normal;
    }
    float4 ungraded = color;
    // Fully covered views discard the scene stack. Avoid evaluating its grades
    // and grain when their final contribution would be zero.
    if ( volumeCoverage < 1.0 ) {
        for ( uint index = 0; index < parameters.mMaterialCount; ++index ) {
            PostProcessMaterialData material = materials[index];
            if ( material.mStage == parameters.mStage && material.mBlend.y == 0 ) {
                color = EvaluatePostProcessMaterial( color, material, sampleUv, position.xy, depth, normal );
            }
        }
    }
    // Volume grades all consume the same base. A local weight of one removes
    // the global grade rather than compounding it; partial weights blend smoothly.
    float4 base = color;
    float4 volumeColor = 0.0;
    float totalWeight = 0.0;
    for ( uint index = 0; index < parameters.mMaterialCount; ++index ) {
        PostProcessMaterialData material = materials[index];
        if ( material.mStage == parameters.mStage && material.mBlend.y != 0 ) {
            volumeColor += EvaluatePostProcessMaterial( ungraded, material, sampleUv, position.xy, depth, normal ) * material.mBlend.x;
            totalWeight += material.mBlend.x;
        }
    }
    return base * max( 0.0, 1.0 - totalWeight ) + volumeColor;
}
