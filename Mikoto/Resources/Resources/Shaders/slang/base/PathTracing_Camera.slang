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

// Camera rays: pixel jitter for antialiasing and thin-lens aperture sampling for
// depth of field. Lens samples move the ray origin; every ray of a pixel still
// passes through the same point on the focal plane.

#pragma once

#include "Aperture.slang"

// Shirley-Chiu concentric mapping of the unit square to the unit disk. It keeps
// areas uniform (no clumping at the centre) and low distortion:
//
//   o = 2 u - 1
//   |o.x| > |o.y|:  r = o.x,  theta = pi/4 * ( o.y / o.x )
//   otherwise:      r = o.y,  theta = pi/2 - pi/4 * ( o.x / o.y )
//   p = r ( cos theta, sin theta )
//
// Ref: https://pbr-book.org/4ed/Sampling_Algorithms/Sampling_Multidimensional_Functions
float2 SampleConcentricDisk( float2 sample ) {
    float2 offset = 2.0 * sample - 1.0;

    if ( all( offset == 0.0 ) ) {
        return float2( 0.0 );
    }


    float radius;
    float angle;

    if ( abs( offset.x ) > abs( offset.y ) ) {
        radius = offset.x;
        angle = ( PI * 0.25 ) * ( offset.y / offset.x );
    }
    else {
        radius = offset.y;
        angle = ( PI * 0.5 ) - ( PI * 0.25 ) * ( offset.x / offset.y );
    }

    return radius * float2( cos( angle ), sin( angle ) );
}

// The camera's lens; mirrors RayTracingModule::Lens.
struct ThinLens {
    float4 mRight;   // camera right, aperture radius in meters ( zero is a pinhole )
    float4 mUp;      // camera up, focus distance in meters
    float4 mForward; // camera forward
    float4 mAperture;// blade count, blade curvature, blade rotation in radians

    bool IsPinhole() {
        return mRight.w <= 0.0;
    }
};

// Thin lens: the pinhole ray meets the focal plane (perpendicular to forward,
// at the focus distance f stored in up.w) at
//
//   focus = origin + d * f / ( d . forward )
//
// The origin moves to a point sampled on the aperture of radius right.w and the ray is
// re-aimed at that focus point. PBRT's aperture is a disk; here the diaphragm's blades cut
// it into the shape out-of-focus highlights take: upright behind the focal plane, turned
// upside down in front of it. A circular opening keeps PBRT's concentric mapping.
//
// Ref: https://pbr-book.org/4ed/Cameras_and_Film/Projective_Camera_Models
void ApplyDepthOfField( ThinLens lens, float2 sample, inout float3 origin, inout float3 direction ) {
    float3 focus = origin + direction * ( lens.mUp.w / max( dot( direction, lens.mForward.xyz ), 1e-6 ) );
    Aperture aperture = Aperture( lens.mAperture.x, lens.mAperture.y, lens.mAperture.z );
    float2 opening = aperture.mBladeCurvature >= 1.0 ? SampleConcentricDisk( sample ) : SampleAperture( sample, aperture );
    opening *= lens.mRight.w;
    origin += lens.mRight.xyz * opening.x + lens.mUp.xyz * opening.y;
    direction = normalize( focus - origin );
}

// Unprojects the jittered pixel at two depths and connects them. Perspective rays
// start at the camera position; orthographic rays (mCamera.w != 0) start on the
// near plane at the pixel. NDC y is flipped to match the raster projection.
void GenerateCameraRayFrom( float4x4 inverseViewProjection, float3 cameraPosition, uint2 pixel, float2 jitter, out float3 origin, out float3 direction ) {
    float2 ndc = ( float2( pixel ) + jitter ) / float2( GetPathDimensions() ) * 2.0 - 1.0;
    float4 nearPoint = mul( inverseViewProjection, float4( ndc.x, -ndc.y, 0.0, 1.0 ) );
    float4 farPoint = mul( inverseViewProjection, float4( ndc.x, -ndc.y, 0.5, 1.0 ) );

    nearPoint /= nearPoint.w;
    farPoint /= farPoint.w;

    // An orthographic ray starts on the near plane at this pixel.
    origin = Parameters.mCamera.w != 0.0 ? nearPoint.xyz : cameraPosition;
    direction = normalize( farPoint.xyz - origin );
}

void GenerateCameraRay( uint2 pixel, float2 jitter, out float3 origin, out float3 direction ) {
    GenerateCameraRayFrom( Parameters.mInverseViewProjection, Parameters.mCamera.xyz, pixel, jitter, origin, direction );
}

// Camera motion blur ( sequence renders ): a sample's time τ is uniform over the shutter, and its
// ray blends the ray through the same film point from the camera where the shutter opens with the
// one from where it closes, by τ. Linear in position and direction, which is exact for a camera
// that slides and close for one that turns by the small angle of one frame.
void GenerateShutterCameraRay( uint2 pixel, float2 jitter, float time, out float3 origin, out float3 direction ) {
    GenerateCameraRay( pixel, jitter, origin, direction );

    if ( Parameters.mShutter.w == 0.0 ) {
        return;
    }

    float3 openOrigin;
    float3 openDirection;
    GenerateCameraRayFrom( Parameters.mShutterInverseViewProjection, Parameters.mShutter.xyz, pixel, jitter, openOrigin, openDirection );
    origin = lerp( openOrigin, origin, time );
    direction = normalize( lerp( openDirection, direction, time ) );
}
