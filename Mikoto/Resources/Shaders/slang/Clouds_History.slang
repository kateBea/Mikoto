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

// Reads the reprojected cloud history for the temporal passes. Clouds move with the wind as well
// as the camera, so history is read at the point's position one frame ago. It is rejected when
// the cloud distance or the occluder distance changed.

#pragma once

#include "Clouds_Common.slang"

// The history's cloud distance must match within 8 steps or 15% of the distance; the occluder's
// within 2 metres or 2%. The mean cloud distance of a jittered march varies by about a step per
// frame, and a step grows with the ray's length through a sky layer: a tighter tolerance threw
// away the history of every moving view and left the raw noise on screen.
static const float kCloudDistanceToleranceSteps = 8.0;
static const float kCloudDistanceTolerance = 0.15;
static const float kCloudOccluderToleranceMetres = 2.0;
static const float kCloudOccluderTolerance = 0.02;

struct CloudHistory {
    float3 mRadiance;
    float3 mTransmittance;
    bool mValid;
};

// Catmull-Rom history reads. A bilinear read blurs the history a little every frame, and over the
// ~10 frames the filter keeps, cloud edges went soft. The 4x4 Catmull-Rom kernel is folded into
// nine bilinear taps by merging the two middle weights of each axis ( Jimenez, "Filmic SMAA",
// SIGGRAPH 2016; Pettineo's 9-tap version: https://gist.github.com/TheRealMJP/c83b8c0f46b63f3a88a5986f4fa982b1 ).
float3 CloudCatmullRom( uint texture, SamplerState linearSampler, float2 uv, float2 size ) {
    float2 position = uv * size;
    float2 center = floor( position - 0.5 ) + 0.5;
    float2 f = position - center;

    // Catmull-Rom weights of the four texels around the sample, per axis.
    float2 w0;
    float2 w1;
    float2 w2;
    float2 w3;
    CloudCatmullRomWeights( f, w0, w1, w2, w3 );

    // The middle pair becomes one bilinear tap placed between them by their weights.
    float2 w12 = w1 + w2;
    float2 p0 = ( center - 1 ) / size;
    float2 p12 = ( center + w2 / w12 ) / size;
    float2 p3 = ( center + 2 ) / size;

    float3 result = 0;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p0.x, p0.y ), 0 ).rgb * w0.x * w0.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p12.x, p0.y ), 0 ).rgb * w12.x * w0.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p3.x, p0.y ), 0 ).rgb * w3.x * w0.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p0.x, p12.y ), 0 ).rgb * w0.x * w12.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p12.x, p12.y ), 0 ).rgb * w12.x * w12.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p3.x, p12.y ), 0 ).rgb * w3.x * w12.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p0.x, p3.y ), 0 ).rgb * w0.x * w3.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p12.x, p3.y ), 0 ).rgb * w12.x * w3.y;
    result += cloudImages2D[texture].SampleLevel( linearSampler, float2( p3.x, p3.y ), 0 ).rgb * w3.x * w3.y;

    // The negative lobes can undershoot at hard edges.
    return max( result, 0 );
}

// The history of the cloud at a distance along this pixel's ray, in images of the given size.
CloudHistory ReadCloudHistory( CloudsFrameData frame, float2 uv, float2 size, float cloudDistance, float surface ) {
    CloudHistory result;
    result.mRadiance = 0;
    result.mTransmittance = 1;
    result.mValid = false;

    if ( frame.mHistoryValid == 0 || frame.mDebugView != 0 || cloudDistance <= 0 ) {
        return result;
    }

    CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCamera, 0 );
    CameraRay ray = GetCameraRay( camera, uv );
    float3 origin = ray.mOrigin;
    float3 direction = ray.mDirection;
    float3 position = origin + direction * cloudDistance;

    // Undo the containing cloud's wind before projecting into the previous camera.
    float3 velocity = 0;

    for ( uint index = 0; index < frame.mCloudCount; ++index ) {
        CloudRecord cloud = LoadCloud( frame, index );

        if ( all( abs( CloudLocalPosition( cloud, position ) ) <= 0.5 ) ) {
            velocity = cloud.mWind.xyz;
            break;
        }
    }

    float3 previous = position - velocity * frame.mElapsed;
    float4 clip = mul( frame.mPreviousViewProjection, float4( previous, 1 ) );
    float2 previousUv = float2( clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5 );

    if ( clip.w <= 0 || any( previousUv < 0 ) || any( previousUv > 1 ) ) {
        return result;
    }

    // Colours read sharp; the distances in alpha stay bilinear, since sharpening a jump in
    // distance would invent distances that are on neither side.
    SamplerState linearSampler = cloudSamplers[frame.mClampSampler];
    float historyDistance = LoadCloudDistance( cloudImages2D[parameters.mHistory].SampleLevel( linearSampler, previousUv, 0 ).a );
    float historySurface = LoadCloudDistance( cloudImages2D[parameters.mHistoryMetadata].SampleLevel( linearSampler, previousUv, 0 ).a );

    float expected = length( previous - frame.mPreviousCamera.xyz );
    float tolerance = max( frame.mStepLength * kCloudDistanceToleranceSteps, cloudDistance * kCloudDistanceTolerance );
    bool sameCloud = historyDistance > 0 && abs( historyDistance - expected ) < tolerance;
    bool sameOccluder = abs( historySurface - surface ) < max( kCloudOccluderToleranceMetres, surface * kCloudOccluderTolerance );

    if ( sameCloud && sameOccluder ) {
        result.mRadiance = CloudCatmullRom( parameters.mHistory, linearSampler, previousUv, size );
        result.mTransmittance = saturate( CloudCatmullRom( parameters.mHistoryMetadata, linearSampler, previousUv, size ) );
        result.mValid = true;
    }

    return result;
}
