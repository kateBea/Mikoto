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

// Cloud shadows on surfaces, fog and water ( 38a ): one lookup in the cloud shadow map, written
// once per frame by CloudsShadowMap_Comp. Receivers include only this file, not the cloud density
// code, and their cost no longer grows with the number of clouds.
//
// The map stores, per sun-space texel, the total optical depth tau through every cloud that casts
// shadows and the depth range [ bottom, top ] it spans along the sun direction. A receiver at
// depth d sees the part above it, assuming extinction is spread evenly over the range:
//
//   tau( d ) = tau saturate( ( top - d ) / ( top - bottom ) ),   visibility = exp( -tau( d ) )
//
// Ground under a cloud gets the whole column; fog inside a cloud gets part of it, which gives
// light shafts below and inside clouds. A shared cloud shadow volume for surfaces and fog is
// described in Hillaire, "Physically Based Sky, Atmosphere and Cloud Rendering in Frostbite",
// SIGGRAPH 2016 Physically Based Shading course.

#pragma once

#include "Clouds_Types.slang"

// Only the sun is shadowed: other directional lights get no cloud shadow.
static const float kCloudShadowSunCosine = 0.999;

// A position this close to a cascade edge uses the next cascade, which covers it with margin.
static const float kCloudShadowCascadeMargin = 0.02;

static const float kCloudShadowMinimumRange = 1e-3;

// The sun-space position of a world point in a cascade: xy in [ 0, 1 ] across the cascade, z the
// depth along the sun direction from the cascade centre.
float3 CloudShadowCoordinates( CloudShadowRecord shadow, uint cascade, float3 position ) {
    float4 bounds = shadow.mCascades[cascade];
    float3 offset = position - bounds.xyz;
    float2 xy = float2( dot( offset, shadow.mRight.xyz ), dot( offset, shadow.mUp.xyz ) ) / ( 2 * bounds.w ) + 0.5;

    return float3( xy, dot( offset, shadow.mToSun.xyz ) );
}

// The atlas holds the cascades side by side; clamping to the cascade's own texel centres keeps
// bilinear filtering from reading its neighbour.
float2 CloudShadowAtlasUv( CloudShadowRecord shadow, uint cascade, float2 xy ) {
    uint width;
    uint height;
    cloudImages2D[NonUniformResourceIndex( shadow.mOpticalDepth )].GetDimensions( width, height );

    float halfTexel = 0.5 * kCloudShadowCascades / float( width );
    float x = clamp( xy.x, halfTexel, 1 - halfTexel );

    return float2( ( float( cascade ) + x ) / kCloudShadowCascades, saturate( xy.y ) );
}

// Transmittance of the clouds between a point and the sun; 1 without clouds or for other lights.
float3 CloudSurfaceShadow( uint64_t frameAddress, float3 position, float3 lightDirection ) {
    if ( frameAddress == 0 ) {
        return 1;
    }

    CloudShadowRecord shadow = LoadBufferValue<CloudShadowRecord>( frameAddress, 0 );

    if ( shadow.mEnabled == 0 || dot( lightDirection, shadow.mToSun.xyz ) < kCloudShadowSunCosine ) {
        return 1;
    }

    for ( uint cascade = 0; cascade < kCloudShadowCascades; ++cascade ) {
        float3 coordinates = CloudShadowCoordinates( shadow, cascade, position );

        if ( any( coordinates.xy < kCloudShadowCascadeMargin ) || any( coordinates.xy > 1 - kCloudShadowCascadeMargin ) ) {
            continue;
        }

        float2 uv = CloudShadowAtlasUv( shadow, cascade, coordinates.xy );
        SamplerState linearSampler = cloudSamplers[shadow.mSampler];
        float3 opticalDepth = cloudImages2D[NonUniformResourceIndex( shadow.mOpticalDepth )].SampleLevel( linearSampler, uv, 0 ).rgb;
        float2 range = cloudImages2D[NonUniformResourceIndex( shadow.mDepth )].SampleLevel( linearSampler, uv, 0 ).rg;

        float above = saturate( ( range.x - coordinates.z ) / max( range.x - range.y, kCloudShadowMinimumRange ) );

        return exp( -max( opticalDepth, 0 ) * above );
    }

    return 1;
}
