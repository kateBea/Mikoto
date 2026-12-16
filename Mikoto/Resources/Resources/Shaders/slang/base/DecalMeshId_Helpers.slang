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

// The DBuffer mesh decals' ID target ( DecalModule::RegisterMeshDecalIds ): each pixel holds the
// mesh decal drawn over it as ( geometry slot + 1, triangle ), and 0 where there is none, so the
// target clears to zero like any colour target.

#ifndef MIKOTO_DECAL_MESH_ID_HELPERS
#define MIKOTO_DECAL_MESH_ID_HELPERS

#include "Memory_Helpers.slang"

static const uint kDecalMeshIdNone = 0;

struct DecalMeshIdParams {
    Pointer mScene;
    Pointer mCamera;
    uint mSlot;
    uint mPadding;
};

struct DecalMeshIdVertexOutput {
    nointerpolation uint mFaceFlags : TEXCOORD0;
    float4 mPosition : SV_Position;
};

uint2 PackDecalMeshId( uint slot, uint triangle ) {
    return uint2( slot + 1, triangle );
}

bool HasDecalMeshId( uint2 packed ) {
    return packed.x != kDecalMeshIdNone;
}

// The geometry slot and triangle of a packed ID that HasDecalMeshId accepts.
uint2 UnpackDecalMeshId( uint2 packed ) {
    return uint2( packed.x - 1, packed.y );
}

#endif
