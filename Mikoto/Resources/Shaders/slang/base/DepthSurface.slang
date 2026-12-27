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


// The surface behind a pixel of the depth buffer: where it is, and which way it faces.

#pragma once

#include "Camera_Helpers.slang"
#include "SurfaceGuides.slang"

struct DepthSurface {
    bool mIsSky;
    float mDepth;   // as stored
    float mDistance;// along the view axis
    float3 mWorld;
    float3 mNormal; // of the drawn triangle, towards the camera
};

float2 GetPixelNdc( int2 pixel, int2 size ) {
    float2 uv = ( float2( pixel ) + 0.5 ) / float2( size );
    return float2( uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0 );
}

/** How many pixels a meter takes at a distance from the camera. */
float GetPixelsPerMeter( CameraInfo camera, float distance ) {
    float scale = 0.5 * camera.mScreenDimensions.y * abs( camera.mProjection[1][1] );
    return camera.mProjection[3][3] != 0.0 ? scale : scale / max( distance, 1e-4 );
}

// The step to the neighbor on the same surface. Along a plane the stored depth is linear on the screen, so of the two
// sides the one whose next two depths lie on a line with this one is the surface itself:  | 2 d1 - d2 - d0 |
float3 GetDepthStep( Texture2D<float4> depths, int2 pixel, int2 size, CameraInfo camera, float depth, float3 view, int2 along ) {
    int2 last = size - 1;
    float2 ahead = float2( depths.Load( int3( clamp( pixel + along, 0, last ), 0 ) ).r, depths.Load( int3( clamp( pixel + 2 * along, 0, last ), 0 ) ).r );
    float2 behind = float2( depths.Load( int3( clamp( pixel - along, 0, last ), 0 ) ).r, depths.Load( int3( clamp( pixel - 2 * along, 0, last ), 0 ) ).r );
    float aheadError = all( pixel + along <= last ) ? abs( 2.0 * ahead.x - ahead.y - depth ) : 1e30;
    float behindError = all( pixel - along >= 0 ) ? abs( 2.0 * behind.x - behind.y - depth ) : 1e30;

    return aheadError <= behindError ? CameraViewFromDepth( camera, GetPixelNdc( pixel + along, size ), ahead.x ) - view
                                     : view - CameraViewFromDepth( camera, GetPixelNdc( pixel - along, size ), behind.x );
}

DepthSurface LoadDepthSurface( Texture2D<float4> depths, int2 pixel, int2 size, CameraInfo camera ) {
    DepthSurface surface;
    surface.mDepth = depths.Load( int3( pixel, 0 ) ).r;
    surface.mIsSky = surface.mDepth >= 1.0;
    float3 view = CameraViewFromDepth( camera, GetPixelNdc( pixel, size ), surface.mDepth );
    surface.mDistance = -view.z;
    surface.mWorld = CameraWorldFromView( camera, view );

    float3 normal = float3( 0.0, 0.0, 1.0 );
    if ( !surface.mIsSky ) {
        normal = cross( GetDepthStep( depths, pixel, size, camera, surface.mDepth, view, int2( 0, -1 ) ),
            GetDepthStep( depths, pixel, size, camera, surface.mDepth, view, int2( -1, 0 ) ) );
        float length2 = dot( normal, normal );
        normal = length2 > 0.0 ? normal * rsqrt( length2 ) : float3( 0.0, 0.0, 1.0 );
        normal *= dot( normal, camera.mProjection[3][3] != 0.0 ? float3( 0.0, 0.0, -1.0 ) : view ) > 0.0 ? -1.0 : 1.0;
    }

    surface.mNormal = mul( transpose( ( float3x3 )camera.mViewMatrix ), normal );
    return surface;
}

// ---------------------------------------------------------------------------------------------------------------------
// Far away
// ---------------------------------------------------------------------------------------------------------------------

// The depth buffer's steps grow with the square of the distance: millimeters here, many meters some kilometers away. From
// here on the distance counts that meshes leave beside it ( SurfaceGuides.slang ).
static const float kFarSurface = 100.0;       // meters
static const uint kSameSurfaceSteps = 4;      // of the depth buffer, that the two may differ by
static const float kSameSurfaceShare = 0.002; // of the distance, likewise

/** Meters along the view axis: the mesh's own where it is what the depth buffer shows, else the depth buffer's. */
float LoadSurfaceDistance( Texture2D<float4> depths, Texture2D<float4> distances, int2 pixel, CameraInfo camera ) {
    float depth = depths.Load( int3( pixel, 0 ) ).r;
    float distance = CameraDistanceFromDepth( camera, depth );
    float steps = abs( distance - CameraDistanceFromDepth( camera, asfloat( asuint( depth ) - kSameSurfaceSteps ) ) );
    float exact = distances.Load( int3( pixel, 0 ) ).r;
    return exact > 0.0 && abs( exact - distance ) <= max( steps, kSameSurfaceShare * distance ) ? exact : distance;
}

// As GetDepthStep. Along a plane it is one over the distance that is linear on the screen.
float3 GetDistanceStep( Texture2D<float4> depths, Texture2D<float4> distances, int2 pixel, int2 size, CameraInfo camera, float distance, float3 view, int2 along ) {
    int2 last = size - 1;
    float2 ahead = float2( LoadSurfaceDistance( depths, distances, clamp( pixel + along, 0, last ), camera ),
        LoadSurfaceDistance( depths, distances, clamp( pixel + 2 * along, 0, last ), camera ) );
    float2 behind = float2( LoadSurfaceDistance( depths, distances, clamp( pixel - along, 0, last ), camera ),
        LoadSurfaceDistance( depths, distances, clamp( pixel - 2 * along, 0, last ), camera ) );
    bool isFlat = camera.mProjection[3][3] != 0.0;
    float3 forward = isFlat ? float3( distance, ahead ) : 1.0 / float3( distance, ahead );
    float3 backward = isFlat ? float3( distance, behind ) : 1.0 / float3( distance, behind );
    float aheadError = all( pixel + along <= last ) ? abs( 2.0 * forward.y - forward.z - forward.x ) : 1e30;
    float behindError = all( pixel - along >= 0 ) ? abs( 2.0 * backward.y - backward.z - backward.x ) : 1e30;

    return aheadError <= behindError ? GetGuidePosition( camera, pixel + along, float2( size ), ahead.x ) - view
                                     : view - GetGuidePosition( camera, pixel - along, float2( size ), behind.x );
}

/** The same with @p distances, GBuffer_Distance, which far surfaces need. */
DepthSurface LoadDepthSurface( Texture2D<float4> depths, Texture2D<float4> distances, int2 pixel, int2 size, CameraInfo camera ) {
    DepthSurface surface = LoadDepthSurface( depths, pixel, size, camera );
    if ( surface.mIsSky || surface.mDistance < kFarSurface ) {
        return surface;
    }

    surface.mDistance = LoadSurfaceDistance( depths, distances, pixel, camera );
    float3 view = GetGuidePosition( camera, pixel, float2( size ), surface.mDistance );
    surface.mWorld = CameraWorldFromView( camera, view );

    float3 normal = cross( GetDistanceStep( depths, distances, pixel, size, camera, surface.mDistance, view, int2( 0, -1 ) ),
        GetDistanceStep( depths, distances, pixel, size, camera, surface.mDistance, view, int2( -1, 0 ) ) );
    float length2 = dot( normal, normal );
    if ( length2 > 0.0 ) {
        normal *= rsqrt( length2 );
        normal *= dot( normal, camera.mProjection[3][3] != 0.0 ? float3( 0.0, 0.0, -1.0 ) : view ) > 0.0 ? -1.0 : 1.0;
        surface.mNormal = mul( transpose( ( float3x3 )camera.mViewMatrix ), normal );
    }

    return surface;
}
