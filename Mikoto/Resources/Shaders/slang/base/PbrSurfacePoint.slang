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

// What the shaders that work out a surface hand to the ones that light it.

#pragma once

#include "../openpbr/OpenPbr_Parameters.slang"
#include "AnimeShading.slang"
#include "SurfaceShading_Helpers.slang"

// What lighting needs to know about a point of a surface, whatever drew it.
struct PbrSurfacePoint {
    OpenPbrPoint mOpenPbr;
    uint mModel;// SurfaceModel*
    float3 mNormal;
    float3 mCoatNormal;
    float3 mTangent;       // the anisotropic lobes' direction, once one is anisotropic
    float3 mReceiverNormal;// of the triangle itself, for shadows
    float mOcclusion;      // the material's and its decals'
    float3 mEmission;      // as the viewer sees it, decals' included
    float4 mStylized;      // the stylized looks' settings, zero for the other models
    AnimePoint mAnime;     // zero for the other models
};

// An everyday surface: metal and glossy diffuse, like the ground and most things.
PbrSurfacePoint MakePlainSurfacePoint( float3 color, float metalness, float roughness, float3 normal, float3 receiverNormal, float occlusion, float3 emission ) {
    PbrSurfacePoint point = ( PbrSurfacePoint )0;
    point.mModel = SurfaceModelOpenPbr;
    point.mNormal = normal;
    point.mCoatNormal = normal;
    point.mTangent = float3( 1.0, 0.0, 0.0 );
    point.mReceiverNormal = receiverNormal;
    point.mOcclusion = occlusion;
    point.mEmission = emission;

    point.mOpenPbr.mBaseColor = color;
    point.mOpenPbr.mBaseWeight = 1.0;
    point.mOpenPbr.mMetalness = metalness;
    point.mOpenPbr.mSpecularColor = float3( 1.0 );
    point.mOpenPbr.mSpecularWeight = 1.0;
    point.mOpenPbr.mSpecularRoughness = roughness;
    point.mOpenPbr.mSpecularIor = 1.5;
    point.mOpenPbr.mCoatIor = 1.6;
    point.mOpenPbr.mThinFilmIor = 1.4;
    point.mOpenPbr.mOpacity = 1.0;
    return point;
}
