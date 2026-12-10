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

#ifndef MIKOTO_WATER_REFRACTION_HELPERS_SLANG
#define MIKOTO_WATER_REFRACTION_HELPERS_SLANG

#include "WaterMedium_Helpers.slang"

static const uint kWaterRefractionTapCount = 4;
static const uint kWaterRefractionClipSteps = 8;
static const float kWaterRefractionViewTolerance = .01;// Metres at the interface.
static const float kWaterRefractionHeightTolerance = .02;// Metres below the mean water plane.
static const float kWaterRefractionShallowDistance = 1;// Metres at 63% of full distortion.
static const float kWaterRefractionDistortionScale = .1;
static const float kWaterRefractionBlurPixels = 4;

struct WaterRefractionSample {
    float3 mRadiance;
    float3 mBottom;
    float mGap;
    float mCoverage;
    float mBottomCoverage;
};

bool WaterReadBottom( float raw, int2 pixel, uint2 dimensions, CameraInfo camera,
    WaterSurface surface, float waterViewDepth, out float3 point, out float gap, bool requireBehindInterface = true ) {
    point = 0;
    gap = 1e20;
    if ( raw >= 1 ) {
        return false;
    }
    // Reconstruct the texel that supplied depth, rather than a nearby fractional
    // UV. Mixing the two invents displaced geometry at silhouette boundaries.
    float2 uv = ( float2( pixel ) + .5 ) / float2( dimensions );
    float4 view = mul( camera.mInverseProjection, float4( uv * float2( 2, -2 ) + float2( -1, 1 ), raw, 1 ) );
    if ( abs( view.w ) < 1e-8 ) {
        return false;
    }
    view /= view.w;
    point = camera.mViewPosition.xyz + mul( transpose( ( float3x3 )camera.mViewMatrix ), view.xyz );
    gap = -view.z - waterViewDepth;
    return ( !requireBehindInterface || gap >= -kWaterRefractionViewTolerance ) && WaterDepth( surface, point ) >= -kWaterRefractionHeightTolerance;
}

// GPU Gems 2, 19.2 masks foreground geometry before refracting scene colour:
// https://developer.nvidia.com/gpugems/gpugems2/part-ii-shading-lighting-and-shadows/chapter-19-generic-refraction-simulation
// Apply that rejection to each bilinear colour texel, using opaque depth instead
// of a separate mask. A valid centre depth alone cannot prevent filtered colour
// from including the character beside it. Renormalize only the surviving weights.
WaterRefractionSample WaterSampleRefraction( Texture2D background, Texture2D depth,
    CameraInfo camera, WaterSurface surface, float2 uv, uint2 dimensions, float waterViewDepth, bool requireBehindInterface = true ) {
    WaterRefractionSample sample = ( WaterRefractionSample )0;
    sample.mGap = 1e20;
    if ( any( uv < 0 ) || any( uv >= 1 ) ) {
        return sample;
    }
    float2 texel = uv * float2( dimensions ) - .5;
    int2 basePixel = int2( floor( texel ) );
    float2 fraction = frac( texel );
    float gapSum = 0;
    for ( uint tap = 0; tap < kWaterRefractionTapCount; ++tap ) {
        uint2 corner = uint2( tap & 1, tap >> 1 );
        float2 weights = lerp( 1 - fraction, fraction, float2( corner ) );
        float weight = weights.x * weights.y;
        if ( weight <= 0 ) {
            continue;
        }
        int2 pixel = clamp( basePixel + int2( corner ), int2( 0 ), int2( dimensions ) - 1 );
        float raw = depth.Load( int3( pixel, 0 ) ).r;
        float3 bottom;
        float gap;
        bool validBottom = WaterReadBottom( raw, pixel, dimensions, camera, surface, waterViewDepth, bottom, gap, requireBehindInterface );
        // Clear depth represents sky. It can supply colour, but never a finite
        // bottom or shallow-water distance. Foreground geometry supplies neither.
        if ( validBottom || raw >= 1 ) {
            sample.mRadiance += background.Load( int3( pixel, 0 ) ).rgb * weight;
            sample.mCoverage += weight;
            if ( validBottom ) {
                sample.mBottom += bottom * weight;
                gapSum += gap * weight;
                sample.mBottomCoverage += weight;
            }
        }
    }
    if ( sample.mCoverage > 0 ) {
        sample.mRadiance /= sample.mCoverage;
    }
    if ( sample.mBottomCoverage > 0 ) {
        sample.mBottom /= sample.mBottomCoverage;
        sample.mGap = gapSum / sample.mBottomCoverage;
    }
    return sample;
}

float2 WaterRefractionOffset( CameraInfo camera, WaterSurface surface, float3 normal, float depthBelow ) {
    // Derive shallowness at the original pixel before testing distorted coverage.
    float shallow = 1 - exp( -max( depthBelow, 0.0 ) / kWaterRefractionShallowDistance );
    float3 slope = normal - WaterUp( surface ) * dot( normal, WaterUp( surface ) );
    return mul( ( float3x3 )camera.mViewMatrix, slope ).xy *
        float2( kWaterRefractionDistortionScale, -kWaterRefractionDistortionScale ) * shallow;
}

WaterRefractionSample WaterResolveRefraction( Texture2D background, Texture2D depth,
    CameraInfo camera, WaterSurface surface, float2 origin, float2 offset, uint2 dimensions,
    float waterViewDepth, WaterRefractionSample original, out float2 uv ) {
    uv = origin + offset;
    WaterRefractionSample sample = WaterSampleRefraction( background, depth, camera, surface, uv, dimensions, waterViewDepth );
    if ( sample.mCoverage > 0 || original.mCoverage <= 0 ) {
        return sample;
    }
    // The requested offset reaches an occluder or leaves the viewport. Shorten it
    // to the last visible background instead of snapping an entire distortion-
    // sized band back to zero. Extra reads are confined to rejected offsets.
    float low = 0;
    float high = 1;
    sample = original;
    uv = origin;
    // Refine to about one pixel, with an eight-step upper bound for large offsets.
    float2 pixelOffset = abs( offset * float2( dimensions ) );
    uint steps = uint( clamp( ceil( log2( max( max( pixelOffset.x, pixelOffset.y ), 1.0 ) ) ), 1.0, float( kWaterRefractionClipSteps ) ) );
    for ( uint step = 0; step < steps; ++step ) {
        float middle = .5 * ( low + high );
        float2 candidateUv = origin + offset * middle;
        WaterRefractionSample candidate = WaterSampleRefraction( background, depth, camera, surface, candidateUv, dimensions, waterViewDepth );
        if ( candidate.mCoverage > 0 ) {
            low = middle;
            uv = candidateUv;
            sample = candidate;
        }
        else {
            high = middle;
        }
    }
    return sample;
}

#endif
