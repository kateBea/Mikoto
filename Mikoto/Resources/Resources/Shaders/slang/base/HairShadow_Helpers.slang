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

// Hair casting into the sun's opacity shadow maps ( HairModule::RegisterHairShadows,
// base/HairOpacityShadow_Helpers ): the strands' parameters and varyings, shared by HairShadow_Vert,
// HairOpacityDepth_Frag and HairOpacity_Frag.

#pragma once

#include "Hair_Types.slang"
#include "Memory_Helpers.slang"
#include "ShadowMap_Helpers.slang"

struct HairShadowParameters {
    float4 mToLight;    // World direction toward the light, xyz.
    uint64_t mPositions;
    uint64_t mGrooms;
    uint64_t mRecords;  // ShadowRecord array ( ShadowMappingModule ).
    uint mGroom;
    uint mStride;
    float mWidthScale;
    uint mRecord;       // The light's record.
    uint mFace;         // The cascade.
    float mMapSize;     // Cascade resolution in texels.
};
MKT_DECLARE_PUSH_CONSTANT( HairShadowParameters, parameters );

struct HairShadowVaryings {
    float mCoverage : TEXCOORD0;// The strand's share of the texel-wide quad.
    float4 mPosition : SV_Position;
};
