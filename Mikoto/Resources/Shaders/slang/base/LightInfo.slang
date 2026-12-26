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

// CPU-mirrored direct-light records. Color, direction, shape and range fields are shared by
// clustered surface lighting and participating-media lighting.

#pragma once

static const int LIGHT_TYPE_POINT = 1;
static const int LIGHT_TYPE_SPOT = 2;
static const int LIGHT_TYPE_DIRECTIONAL = 0;
static const int LIGHT_TYPE_AREA = 3;
static const int LIGHT_TYPE_INACTIVE = -1;

// Values preserve renderer::AreaLightShape's serialized rectangle/mesh identities.
enum class RasterAreaShape : uint {
    eRectangle = 0,
    eMesh = 1,
    eSphere = 2,
    eTube = 3
};

// What decides whether a light reaches a point: the part every light of a list is read for.
struct LightReach {
    float4 mPosition; // w an area light's RasterAreaShape
    float4 mDirection;// w marks the directional light used as the atmospheric sun, and area lights with two sides
    float mCutOff;
    float mOuterCutOff;
    float mRadius;
    int mActiveLightType;
};

// The rest, read for the lights that do.
struct LightDetails {
    float4 mDiffuse;
    float4 mAreaAxisX;
    float4 mAreaAxisY;
    uint4 mAreaEmission;
    float4 mAreaEmissionUv;
    float mIntensity;
    int mShadowIndex;
    uint mShadowSlot;
    float mPadding;
};

// A whole light, for shading.
struct LightInfo {
    float4 mPosition;
    float4 mDirection;
    float4 mDiffuse;  // Linear color; light with color × mIntensity.

    float mCutOff;
    float mOuterCutOff;

    // Photometric amount × kPhotometricScale ( 1e-4, Renderer/Core/LightUnits.hh ):
    //   directional  illuminance ( lx ):                          E = mIntensity cos θ
    //   point, spot  luminous intensity ( cd ): I = Φ / 4π for points, Φ / Ω over the cone for spots
    //                ( Φ in lm, Ω = 2π( 1 − cos θ_outer ) ):          E = mIntensity window / d² cos θ
    //   area         luminance ( cd/m² ):                          E = mIntensity × form factor
    float mIntensity;
    float mRadius;

    int mActiveLightType;

    int mShadowIndex;
    uint mShadowSlot;
    float mPadding;

    float4 mAreaAxisX;     // Unit right, half width or tube half length.
    float4 mAreaAxisY;     // Unit up, half height. Padding stores the sphere/tube source radius.
    uint4 mAreaEmission;   // Texture, sampler, manual sRGB decode, mip count. Invalid texture = flat colour.
    float4 mAreaEmissionUv;// Source material's UV scale and offset.
};

LightInfo CombineLight( LightReach reach, LightDetails details ) {
    LightInfo light;
    light.mPosition = reach.mPosition;
    light.mDirection = reach.mDirection;
    light.mDiffuse = details.mDiffuse;
    light.mCutOff = reach.mCutOff;
    light.mOuterCutOff = reach.mOuterCutOff;
    light.mIntensity = details.mIntensity;
    light.mRadius = reach.mRadius;
    light.mActiveLightType = reach.mActiveLightType;
    light.mShadowIndex = details.mShadowIndex;
    light.mShadowSlot = details.mShadowSlot;
    light.mPadding = details.mPadding;
    light.mAreaAxisX = details.mAreaAxisX;
    light.mAreaAxisY = details.mAreaAxisY;
    light.mAreaEmission = details.mAreaEmission;
    light.mAreaEmissionUv = details.mAreaEmissionUv;
    return light;
}

LightReach GetLightReach( LightInfo light ) {
    LightReach reach;
    reach.mPosition = light.mPosition;
    reach.mDirection = light.mDirection;
    reach.mCutOff = light.mCutOff;
    reach.mOuterCutOff = light.mOuterCutOff;
    reach.mRadius = light.mRadius;
    reach.mActiveLightType = light.mActiveLightType;
    return reach;
}
