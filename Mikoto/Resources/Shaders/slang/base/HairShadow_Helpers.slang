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

// Hair casting shadows ( HairModule ): into the sun's opacity shadow maps
// ( base/HairOpacityShadow_Helpers ), and into the maps of point and spot lights with everything
// else. The strands' parameters and varyings, shared by HairShadow_Vert and its pixel shaders.

#pragma once

#include "Hair_Types.slang"
#include "Memory_Helpers.slang"
#include "ShadowMap_Helpers.slang"

struct HairShadowParameters {
    float4 mLight;      // The sun: world direction toward it, w 0. Others: position, w the range.
    uint64_t mPositions;
    uint64_t mGrooms;
    uint64_t mRecords;  // ShadowRecord array ( ShadowMappingModule ).
    uint mGroom;
    uint mStride;
    float mWidthScale;
    uint mRecord;       // The light's record.
    uint mFace;         // The cascade, or the side of a point light's cube.
    float mMapSize;     // The map's resolution in texels.
};
MKT_DECLARE_PUSH_CONSTANT( HairShadowParameters, parameters );

struct HairShadowVaryings {
    float mCoverage : TEXCOORD0;// The strand's share of the texel-wide quad.
    float3 mWorld : TEXCOORD1;
    nointerpolation uint mStrand : TEXCOORD2;
    float4 mPosition : SV_Position;
};
