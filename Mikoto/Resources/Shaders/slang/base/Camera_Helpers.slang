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
static const uint kShadowDebugViewShadowPath = 2;

struct CameraInfo {
    float4x4 mViewMatrix;
    float4x4 mProjection;

    float4x4 mInverseProjection;
    float4x4 mInverseViewProjection;

    float4 mViewPosition;
    float4 mPlanes;
    float4 mScreenDimensions;

    float mGamma;
    float mExposure;
    uint mShadowDebugView;// kShadowDebugView*
    uint64_t mVolumes;
    uint64_t mFogFrame;

    uint64_t mAtmosphere;
    uint mAtmosphereTransmittance;
    uint mAtmosphereSampler;
    uint64_t mClouds;

    // The world's grooms, for hair shadows on other surfaces ( Hair_Types.slang ).
    uint64_t mHairGrooms;
    uint64_t mHairDensity;
    uint mHairGroomCount;
    uint64_t mHairShadow;// HairOpacityRecord ( base/HairOpacityShadow_Helpers ), or 0.

    // Order-independent transparency's frame record ( Transparency_Helpers.slang ); 0 without.
    uint64_t mTransparency;

    // The decals' frame record ( Decal_Helpers.slang ); 0 without.
    uint64_t mDecals;

    // The reflection probes' frame record ( ReflectionProbe_Helpers.slang ); 0 without.
    uint64_t mReflectionProbes;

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

// World position of a depth-buffer sample, in two steps: view space through the inverse
// projection, then world through the view's rotation R and translation t, x = Rᵀ( v - t ).
// One inverse view-projection matrix mixes the camera's position into the projection's large
// terms in single precision and loses millimetres, which is enough for a floor to fall below
// itself and shadow itself under a 2 mm shadow bias.
float3 CameraWorldFromDepth( CameraInfo camera, float2 ndc, float depth ) {
    float3 view = CameraViewFromDepth( camera, ndc, depth );
    float3x3 rotation = float3x3( camera.mViewMatrix[0].xyz, camera.mViewMatrix[1].xyz, camera.mViewMatrix[2].xyz );
    float3 translation = float3( camera.mViewMatrix[0].w, camera.mViewMatrix[1].w, camera.mViewMatrix[2].w );
    return mul( transpose( rotation ), view - translation );
}

// Depth prepass and shaded passes must agree down to the last depth bit.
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
