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

#ifndef MIKOTO_WATER_REFRACTION_FRAME_HELPERS_SLANG
#define MIKOTO_WATER_REFRACTION_FRAME_HELPERS_SLANG

#include "Camera_Helpers.slang"

static const uint kPbrWaterRefractionPass = 1u << 27;
static const uint kTerrainWaterRefractionPass = 1u << 31;
static const float kWaterRefractionGuardBand = 2;

struct WaterRefractionFrame {
    float4 mPlane;
    CameraInfo mCamera;
};

// Keep geometry below the mean water plane. Fragment clipping preserves the
// submerged part of intersecting meshes instead of dropping their whole bounds.
void ClipWaterRefraction( float3 world, float4 plane ) {
    clip( -dot( float4( world, 1 ), plane ) );
}

// Both capture and water sampling use this transform; no per-pixel frame-buffer
// load or independently rounded projection is required.
CameraInfo GetWaterRefractionCamera( CameraInfo camera ) {
    // Keep view pose and lighting bindings, but widen the capture. Refraction
    // can expose a floor point outside the main viewport; sampling its border
    // or crossfading back to the main image produces the visible lower-screen arc.
    float4x4 scale = float4x4( 1 / kWaterRefractionGuardBand, 0, 0, 0,
        0, 1 / kWaterRefractionGuardBand, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 );
    float4x4 inverseScale = float4x4( kWaterRefractionGuardBand, 0, 0, 0,
        0, kWaterRefractionGuardBand, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 );
    camera.mProjection = mul( scale, camera.mProjection );
    camera.mInverseProjection = mul( camera.mInverseProjection, inverseScale );
    camera.mInverseViewProjection = mul( camera.mInverseViewProjection, inverseScale );
    // The water compositor integrates camera-to-surface media. Its background
    // must not use main-camera froxels; retain world volume bindings for shadows
    // along the light-to-bottom path evaluated by PBR shading.
    camera.mFogFrame = 0;
    return camera;
}

#endif
