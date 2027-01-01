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

#include "CameraMath.slang"
