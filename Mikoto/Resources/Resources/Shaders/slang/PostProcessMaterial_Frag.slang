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
#include "base/Camera_Helpers.slang"
#include "base/ChromaticAberration_Helpers.slang"
#include "base/ColorGradient_Helpers.slang"
#include "base/ColorGrading_Helpers.slang"
#include "base/FilmGrain_Helpers.slang"
#include "base/LensDistortion_Helpers.slang"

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
};

struct DrawParams {
    Pointer mMaterials;
    uint mSceneImage;
    uint mSampler;
    uint mMaterialCount;
    uint mStage;
    float mElapsedSeconds;
    uint mPadding;
    float2 mChromaticOffsetPixels;
    Pointer mCamera;
    uint mDepth;
    uint mHasDepth;
};

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_SAMPLERS samplers;

float4 EvaluatePostProcessMaterial( float4 color, PostProcessMaterialData material,
    float2 uv, float2 pixel, float depth ) {
    color.rgb = ApplyColorCorrection( color.rgb, material.mCorrection );
    color.rgb = ApplyColorGrading( color.rgb, material.mGrading );
    // Preserve the existing legacy material adjustment independently of the new
    // calibrated correction/creative grading groups, including old asset files.
    float luminance = dot( color.rgb, kGradingLuminance );
    float3 saturated = lerp( luminance.xxx, color.rgb, material.mSaturation );
    float3 legacy = max( ( saturated - 0.5 ) * material.mContrast + 0.5, 0.0 ) * material.mTintColor.rgb;
    color.rgb = lerp( color.rgb, legacy, material.mTintColor.a );
    float coordinate = GetColorGradientCoordinate( material.mGradient, uv, 0.0, 0.0, 0.0,
        depth, dot( color.rgb, kGradingLuminance ) );
    color = ApplyColorGradient( color, material.mGradient, coordinate );
    color.rgb = ApplyBooleanFilmGrain( color.rgb, pixel, parameters.mElapsedSeconds, material.mGrain );
    return color;
}

[shader( "fragment" )]
float4 main( float2 uv : TEXCOORD0, float4 position : SV_Position ) : SV_Target0 {
    Texture2D source = textures[parameters.mSceneImage];
    SamplerState sampler = samplers[parameters.mSampler];
    BufferReference<PostProcessMaterialData> materials = ( BufferReference<PostProcessMaterialData> )parameters.mMaterials;
    float2 sampleUv = uv;
    // One geometric resampling per stage avoids repeatedly filtering scene color.
    // Priority-weighted lens coefficients blend against the scene material lens.
    LensDistortionData sceneLens = {};
    sceneLens.mFocalScale = float4( 1.0, 1.0, 1.0, 0.0 );
    sceneLens.mTangentialCenter.zw = 0.5;
    LensDistortionData lens = {};
    float volumeCoverage = 0.0;
    bool hasLens = false;
    for ( uint index = 0; index < parameters.mMaterialCount; ++index ) {
        PostProcessMaterialData material = materials[index];
        if ( material.mBlend.y == 0 ) {
            if ( material.mLens.mRadial.w != 0 && !hasLens ) {
                sceneLens = material.mLens;
                hasLens = true;
            }
        }
        else {
            // Disabled effects are the identity and still consume volume
            // coverage, allowing an interior volume to turn off a global lens.
            float weight = material.mBlend.x;
            LensDistortionData volumeLens = material.mLens;
            if ( volumeLens.mRadial.w == 0 ) {
                volumeLens = {};
                volumeLens.mFocalScale = float4( 1.0, 1.0, 1.0, 0.0 );
                volumeLens.mTangentialCenter.zw = 0.5;
            }
            lens.mRadial += volumeLens.mRadial * weight;
            lens.mTangentialCenter += volumeLens.mTangentialCenter * weight;
            lens.mFocalScale += volumeLens.mFocalScale * weight;
            volumeCoverage += weight;
        }
    }
    float sceneWeight = max( 0.0, 1.0 - volumeCoverage );
    lens.mRadial += sceneLens.mRadial * sceneWeight;
    lens.mTangentialCenter += sceneLens.mTangentialCenter * sceneWeight;
    lens.mFocalScale += sceneLens.mFocalScale * sceneWeight;
    hasLens = lens.mRadial.w > 0;
    if ( hasLens && !GetLensDistortionUv( uv, lens, sampleUv ) ) {
        return float4( 0.0, 0.0, 0.0, 1.0 );
    }
    float4 color;
    if ( any( parameters.mChromaticOffsetPixels != 0.0 ) ) {
        uint width;
        uint height;
        source.GetDimensions( width, height );
        color = SampleChromaticAberration( source, sampler, sampleUv, 1.0 / float2( width, height ), parameters.mChromaticOffsetPixels );
    }
    else {
        color = source.SampleLevel( sampler, sampleUv, 0 );
    }
    float depth = 0.0;
    if ( parameters.mHasDepth != 0 ) {
        float hardwareDepth = textures[parameters.mDepth].SampleLevel( sampler, sampleUv, 0 ).r;
        CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
        float4 view = mul( camera.mInverseProjection, float4( sampleUv * 2.0 - 1.0, hardwareDepth, 1.0 ) );
        depth = abs( view.z / view.w );
    }
    // Preserve the ungraded input for volume overrides. A scene component can
    // also supply a volume's material without being disabled globally or applied
    // twice inside the volume. Both paths evaluate in the same color space.
    float4 ungraded = color;
    // Fully covered views discard the scene stack. Avoid evaluating its grades
    // and grain when their final contribution would be zero.
    if ( volumeCoverage < 1.0 ) {
        for ( uint index = 0; index < parameters.mMaterialCount; ++index ) {
            PostProcessMaterialData material = materials[index];
            if ( material.mStage == parameters.mStage && material.mBlend.y == 0 ) {
                color = EvaluatePostProcessMaterial( color, material, sampleUv, position.xy, depth );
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
            volumeColor += EvaluatePostProcessMaterial( ungraded, material, sampleUv, position.xy, depth ) * material.mBlend.x;
            totalWeight += material.mBlend.x;
        }
    }
    return base * max( 0.0, 1.0 - totalWeight ) + volumeColor;
}
