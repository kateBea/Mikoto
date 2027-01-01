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

// Map HDR scene radiance into the display range with the selected tone mapper and encode it for
// the display ( sRGB, or PQ for HDR10 ). Exposure and optional bloom composition are applied
// according to the pass settings. The lens's chromatic aberration reads the HDR scene and its bloom
// here, before the tone curve, as a camera's would ( ChromaticAberration_Helpers.slang ).

#pragma once

#include "base/Base.slang"
#include "base/Bloom_Helpers.slang"
#include "base/Camera_Helpers.slang"
#include "base/ChromaticAberration_Helpers.slang"
#include "base/ExposureColors.slang"
#include "base/Lightness.slang"
#include "base/LocalExposure.slang"
#include "base/Memory_Helpers.slang"
#include "base/Tonemap_Helpers.slang"

struct FSOutput {
    float4 mColor : SV_Target0;
};

struct FSInput {
    float2 mUV : TEXCOORD0;
};

struct DrawParams {
    uint mTextureSamplerID;
    uint mBasicSamplerID;

    float mExposure;
    int mToneMapType;
    uint mBloomImageID;
    uint mBloomSamplerID;
    float mBloomStrength;
    float mBloomRemainder;
    uint mVisualizeDepthOfField;
    Pointer mExposureHistory;
    uint mAutoExposureEnabled;
    uint mLuminanceView;// kLuminanceView*
    DisplayOutput mOutput;
    float mAberrationWidth; // the fringe's width at a corner, percent of the half-diagonal; zero: off
    float mAberrationStart; // field height the fringe starts at ( 0 centre, 1 corner )
    float2 mLocalTiles;     // for GetLocalExposure, as the next
    float2 mLocalStrength;
    uint mLocalGrid;        // or kNoLocalGrid
    uint mLocalSampler;
};

static const uint kNoLocalGrid = 0xffffffffu;

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D ) textures;
MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) localGrids;

MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

// Views of the image's brightness, mirroring graphics::LuminanceView: the grey of each pixel's
// luminance, the grey that looks as bright as its colour, and how many stops lie between the two.
static const uint kLuminanceViewOff = 0;
static const uint kLuminanceViewLuminance = 1;
static const uint kLuminanceViewLightness = 2;
static const uint kLuminanceViewDifference = 3;
static const uint kLuminanceViewExposure = 4;// a color per stop around middle grey

// The difference runs from black over orange at half this many stops to white, which only
// saturated blues reach.
static const float kLightnessViewStops = 2.25;
static const float3 kLightnessViewMiddle = float3( 1.0, 0.3, 0.03 );

float4 ShowLuminance( float3 color, float exposure ) {
    float luminance = GetLuminance( max( color, 0.0 ) );
    float scale = GetLightnessScale( color );

    if ( parameters.mLuminanceView == kLuminanceViewExposure ) {
        return float4( EncodeDisplay( GetExposureColor( luminance * exposure ), parameters.mOutput ), 1.0 );
    }

    if ( parameters.mLuminanceView == kLuminanceViewLuminance || parameters.mLuminanceView == kLuminanceViewLightness ) {
        float grey = parameters.mLuminanceView == kLuminanceViewLightness ? luminance * scale : luminance;
        return ApplyToneMapping( float4( float3( grey ), 1.0 ), parameters.mToneMapType, exposure, parameters.mOutput );
    }

    float position = saturate( log2( scale ) / kLightnessViewStops );
    float3 ramp = position < 0.5 ? kLightnessViewMiddle * ( 2.0 * position ) : lerp( kLightnessViewMiddle, float3( 1.0 ), 2.0 * position - 1.0 );
    return float4( EncodeDisplay( ramp, parameters.mOutput ), 1.0 );
}

// HDR scene colour with its bloom, as the lens sees it.
struct TonemapSource : IChromaticAberrationSource {
    Texture2D mScene;
    SamplerState mSampler;
    bool mHasBloom;

    float3 Sample( float2 uv ) {
        float4 color = mScene.SampleLevel( mSampler, uv, 0 );

        if ( mHasBloom ) {
            float3 bloom = textures[parameters.mBloomImageID].SampleLevel( samplers[parameters.mBloomSamplerID], uv, 0 ).rgb;
            color = BloomComposite( color, bloom, parameters.mBloomStrength, parameters.mBloomRemainder );
        }

        return color.rgb;
    }
};

[shader( "fragment" )]
FSOutput main( FSInput input ) {
    FSOutput output;

    Texture2D texture = textures[parameters.mTextureSamplerID];
    SamplerState sampler = samplers[parameters.mBasicSamplerID];

    float4 color = texture.Sample( sampler, input.mUV );
    if ( parameters.mVisualizeDepthOfField != 0 ) {
        output.mColor = color;
        return output;
    }

    TonemapSource source;
    source.mScene = texture;
    source.mSampler = sampler;
    source.mHasBloom = parameters.mBloomStrength > 0.0;

    uint width;
    uint height;
    texture.GetDimensions( width, height );
    color.rgb = SampleChromaticAberration( source, input.mUV, float2( width, height ), parameters.mAberrationWidth, parameters.mAberrationStart );

    // Preserve manual exposure outside an enabled zone and in image previews.
    // Auto metering supplies the exposure itself; multiplying the old manual
    // value here would move the requested middle grey and double compensation.
    float exposure = parameters.mExposure;
    if ( parameters.mAutoExposureEnabled != 0 && parameters.mExposureHistory != 0 ) {
        exposure = LoadBufferValue<float4>( parameters.mExposureHistory, 0 ).z;
    }

    if ( parameters.mLuminanceView != kLuminanceViewOff ) {
        output.mColor = ShowLuminance( color.rgb, exposure );
        return output;
    }

    if ( parameters.mLocalGrid != kNoLocalGrid ) {
        color.rgb *= GetLocalExposure( localGrids[parameters.mLocalGrid], samplers[parameters.mLocalSampler], input.mUV,
            parameters.mLocalTiles, GetLuminance( max( color.rgb, 0.0 ) ), exposure, parameters.mLocalStrength );
    }

    output.mColor = ApplyToneMapping( color, parameters.mToneMapType, exposure, parameters.mOutput );

    return output;
}
