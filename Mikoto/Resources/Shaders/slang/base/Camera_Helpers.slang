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

// CPU-mirrored camera matrices and shared world-to-clip projection. The explicit backend
// correction keeps raster passes consistent with the viewport coordinate convention.

#pragma once

#include "../openpbr/OpenPbr_Tables.slang"

// CameraInfo.mShadowDebugView values, mirroring renderer::ShadowDebugView.
static const uint kShadowDebugViewOff = 0;
static const uint kShadowDebugViewCascades = 1;

struct CameraInfo {
    float4x4 mViewMatrix;
    float4x4 mProjection;

    float4x4 mInverseProjection;
    float4x4 mInverseViewProjection;

    float4 mViewPosition;
    float4 mPlanes;
    float4 mScreenDimensions;

    float mExposure;// what the picture is multiplied by before tone mapping; automatic views' is a few frames old
    uint mShadowDebugView;// kShadowDebugView*
    uint64_t mVolumes;
    uint64_t mAir;      // what lies between the camera and things ( AirLight.slang ); 0 without
    uint64_t mFogShadow;// what thick fog and smoke let through of the sun ( FogShadow.slang ); 0 without

    uint64_t mAtmosphere;
    uint mAtmosphereTransmittance;
    uint mAtmosphereSampler;
    uint64_t mClouds;

    // The world's grooms, for hair shadows on other surfaces ( Hair_Types.slang ).
    uint64_t mHairGrooms;
    uint64_t mHairDensity;
    uint mHairGroomCount;
    float mTime;// the world's, in seconds
    uint64_t mHairShadow;// HairOpacityRecord ( base/HairOpacityShadow_Helpers ), or 0.

    // Order-independent transparency's frame record ( Transparency_Helpers.slang ); 0 without.
    uint64_t mTransparency;

    // The decals' frame record ( Decal_Helpers.slang ); 0 without.
    uint64_t mDecals;

    // The reflection probes' frame record ( ReflectionProbe_Helpers.slang ); 0 without.
    uint64_t mReflectionProbes;

    // The light around every point ( AmbientLight.slang ); 0 where it is the sky's alone.
    uint64_t mAmbientLight;

    // The light grid's frame record ( SceneLights.slang ); 0 without.
    uint64_t mLights;

    // Rain, wet ground and snow ( Weather.slang ); 0 without.
    uint64_t mWeather;

    // OpenPBR's tables ( openpbr/OpenPbr_Tables.slang ).
    OpenPbrTableBindings mOpenPbrTables;
};

// View-space position of a depth-buffer sample: ndc in [-1, 1] with +y up, depth as stored.
float3 CameraViewFromDepth( CameraInfo camera, float2 ndc, float depth ) {
    float4 view = mul( camera.mInverseProjection, float4( ndc, depth, 1.0 ) );
    return view.xyz / view.w;
}

// Distance along the view axis of a depth-buffer sample, in metres.
float CameraDistanceFromDepth( CameraInfo camera, float depth ) {
    return abs( CameraViewFromDepth( camera, float2( 0.0 ), depth ).z );
}

// The world position of a point in view space: x = Rᵀ( v - t ), with the view's rotation R and translation t.
float3 CameraWorldFromView( CameraInfo camera, float3 view ) {
    float3x3 rotation = float3x3( camera.mViewMatrix[0].xyz, camera.mViewMatrix[1].xyz, camera.mViewMatrix[2].xyz );
    float3 translation = float3( camera.mViewMatrix[0].w, camera.mViewMatrix[1].w, camera.mViewMatrix[2].w );
    return mul( transpose( rotation ), view - translation );
}

struct CameraRay {
    float3 mOrigin;
    float3 mDirection;
};

static const float2 kCameraRayDepths = float2( 0.25, 0.75 );

// The ray through a pixel. Directions are worked out before the camera's position joins in: subtracting two
// nearby world positions loses the small ray vector far from the origin.
CameraRay GetCameraRay( CameraInfo camera, float2 uv ) {
    float2 ndc = float2( uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0 );
    float3 first = CameraViewFromDepth( camera, ndc, kCameraRayDepths.x );
    float3 second = CameraViewFromDepth( camera, ndc, kCameraRayDepths.y );

    // With reversed depth the larger depth is nearer.
    bool isFirstNear = dot( first, first ) < dot( second, second );
    float3 near = isFirstNear ? first : second;
    float3 far = isFirstNear ? second : first;

    bool isOrthographic = camera.mProjection[3][3] != 0.0;
    float3 direction = normalize( isOrthographic ? far - near : far );
    float3 origin = isOrthographic ? near - direction * dot( near, direction ) : float3( 0.0 );
    float3x3 cameraToWorld = transpose( ( float3x3 )camera.mViewMatrix );

    CameraRay ray;
    ray.mOrigin = camera.mViewPosition.xyz + mul( cameraToWorld, origin );
    ray.mDirection = normalize( mul( cameraToWorld, direction ) );
    return ray;
}

// World position of a depth-buffer sample, in two steps: view space through the inverse
// projection, then world through the view's rotation R and translation t, x = Rᵀ( v - t ).
// One inverse view-projection matrix mixes the camera's position into the projection's large
// terms in single precision and loses millimetres, which is enough for a floor to fall below
// itself and shadow itself under a 2 mm shadow bias.
float3 CameraWorldFromDepth( CameraInfo camera, float2 ndc, float depth ) {
    return CameraWorldFromView( camera, CameraViewFromDepth( camera, ndc, depth ) );
}

// Depth prepass and shaded passes must agree down to the last depth bit.
// The light of an unlit surface's white: its colors come out of the exposure as they are, by day and by night.
float GetUnlitLight( CameraInfo camera ) {
    return camera.mExposure > 0.0 ? 1.0 / camera.mExposure : 1.0;
}

// Prevent pass-specific contraction/reassociation of the projection arithmetic.
float4 CameraClipPosition( float4 worldPosition, CameraInfo camera ) {
    precise float4 viewPosition = mul( camera.mViewMatrix, worldPosition );
    precise float4 clipPosition = mul( camera.mProjection, viewPosition );

    return clipPosition;
}

// Below this view distance a point is at the eye and is not moved.
static const float kCameraMinPullDistance = 1e-6;

// CameraClipPosition, with the point pulled toward the eye by max( distance * relativePull, minimumPull )
// metres. A perspective camera moves it along its view ray ( a scale of the view-space position about
// the eye ), so it keeps its pixel and only its depth changes; an orthographic one moves it along the
// view axis. It is a polygon offset in view space that grows with distance, as depth precision falls.
// Never past the eye. For overlays lying on a surface: mesh decals ( kGeometryDecalMeshBit ).
float4 CameraClipPositionTowardEye( float4 worldPosition, CameraInfo camera, float relativePull, float minimumPull ) {
    precise float4 viewPosition = mul( camera.mViewMatrix, worldPosition );

    // A perspective projection's last row is ( 0, 0, ±1, 0 ); an orthographic one's is ( 0, 0, 0, 1 ).
    if ( camera.mProjection[3][3] == 0.0 ) {
        float distance = length( viewPosition.xyz );
        float pull = max( distance * relativePull, minimumPull );
        viewPosition.xyz *= distance > kCameraMinPullDistance ? saturate( 1.0 - pull / distance ) : 1.0;
    }
    else {
        float depth = abs( viewPosition.z );
        viewPosition.z -= sign( viewPosition.z ) * min( max( depth * relativePull, minimumPull ), depth );
    }

    precise float4 clipPosition = mul( camera.mProjection, viewPosition );
    return clipPosition;
}
