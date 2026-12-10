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

#ifndef MIKOTO_WATER_REFRACTION_LAYER_HELPERS_SLANG
#define MIKOTO_WATER_REFRACTION_LAYER_HELPERS_SLANG

#include "WaterRefraction_Helpers.slang"
#include "WaterScreenSpace_Helpers.slang"

static const uint kWaterRefractionBottomRefinements = 3;

// NVIDIA's Vertex Texture Fetch Water SDK, "Refraction map", renders only
// submerged geometry into its background:
// https://developer.download.nvidia.com/SDK/9.5/Samples/DEMOS/Direct3D9/src/VertexTextureFetchWater/docs/VertexTextureFetchWater.pdf#page=10
// Mikoto expands that view so Snell-displaced floor points remain available near
// the main screen edge. Every sample below uses this same image; mixing it with
// the foreground-containing main image would reintroduce a silhouette or band.
float3 WaterLayerTransmission( Texture2D background, Texture2D depth, CameraInfo camera,
    WaterSurface surface, float3 position, float3 direction, float roughness,
    inout float pathLength, out float depthBelow, out float3 bottom, out float shoreGap ) {
    uint width;
    uint height;
    background.GetDimensions( width, height );
    uint2 dimensions = uint2( width, height );
    float3 up = WaterUp( surface );
    float waterViewDepth = -mul( camera.mViewMatrix, float4( position, 1 ) ).z;
    float2 origin = WaterScreenUv( CameraClipPosition( float4( position, 1 ), camera ) );
    // This image already clips above-water objects. A bent ray can reach a
    // submerged point closer to the camera than the interface's view-space Z;
    // the main-image foreground test would incorrectly reject that valid bed.
    WaterRefractionSample original = WaterSampleRefraction( background, depth, camera, surface,
        origin, dimensions, waterViewDepth, false );
    WaterRefractionSample sample = original;
    shoreGap = original.mGap;
    depthBelow = original.mBottomCoverage > 0 ? max( dot( position - original.mBottom, up ), 0.0 ) : surface.mBounds.z;
    bottom = position - up * depthBelow;
    float2 uv = origin;

    // Intersect Snell's ray with a locally horizontal bed, then resample its
    // elevation. A flat floor converges in one step; a bounded refinement handles
    // the beach slope. The optical path and radiance always use the same bottom.
    for ( uint step = 0; step < kWaterRefractionBottomRefinements; ++step ) {
        float distance = min( depthBelow / max( -dot( direction, up ), .05 ), surface.mScreenSpace.x );
        float3 target = position + direction * distance;
        float4 clip = CameraClipPosition( float4( target, 1 ), camera );
        if ( clip.w <= 0 ) {
            break;
        }
        float2 candidate = WaterScreenUv( clip );
        WaterRefractionSample next = WaterSampleRefraction( background, depth, camera, surface,
            candidate, dimensions, waterViewDepth, false );
        if ( next.mBottomCoverage <= 0 ) {
            // Only the capture's outer guard band can be reached here, not the
            // main viewport border. Keep the last bed sample rather than clamp
            // arbitrary screen color or switch to a different distortion model.
            break;
        }
        uv = candidate;
        sample = next;
        bottom = sample.mBottom;
        depthBelow = max( dot( position - bottom, up ), 0.0 );
    }
    if ( sample.mBottomCoverage > 0 ) {
        bottom = sample.mBottom;
    }
    if ( ( surface.mGeometry.w & kWaterDepthRefraction ) != 0 ) {
        pathLength = sample.mBottomCoverage > 0 ? min( length( bottom - position ), surface.mBounds.z * 5 ) : surface.mBounds.z;
    }
    // The clipped capture clears to no radiance at infinite depth. Absorption
    // and in-scattering supply deep-water appearance, never a foreground color.
    float3 result = sample.mRadiance;
    float total = sample.mCoverage > 0 ? 1 : 0;
    float blur = roughness * roughness * kWaterRefractionBlurPixels;
    if ( blur > .5 ) {
        for ( uint tap = 0; tap < kWaterRefractionTapCount; ++tap ) {
            float2 delta = tap < 2 ? float2( ( tap == 0 ? 1 : -1 ) * blur, 0 ) : float2( 0, ( tap == 2 ? 1 : -1 ) * blur );
            WaterRefractionSample filtered = WaterSampleRefraction( background, depth, camera, surface,
                uv + delta / float2( dimensions ), dimensions, waterViewDepth, false );
            result += filtered.mRadiance * filtered.mCoverage;
            total += filtered.mCoverage;
        }
    }
    return total > 0 ? result / total : float3( 0 );
}

#endif
