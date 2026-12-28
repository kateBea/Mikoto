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

// Pull material geometry, apply instance/skinning/foliage transforms and export the tangent
// frame. World-space attributes feed forward PBR surface shading.

#pragma once

#include "base/Animation_Helpers.slang"
#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"
#include "base/ShadingVertex.slang"

struct DrawParams {
    Pointer mScene;
    Pointer mInstances;

    Pointer mCameraPtr;

    Pointer mMaterialsPtr;

    uint mRayIndirect;
    float mSsaoIntensity;
    uint mSsaoTextureID;

    uint mBrdfColorTargetID;
    uint mPrefilterCubeRtID;
    uint mIrradianceCubeRtID;

    uint mSamplerCubeID;
    uint mSamplerBasicID;

    uint mPrefilterMipLevelsAndSkybox;
    float mScaleIblAmbient;

    uint mRayDirect;

    uint mShadowInfoBufferID;
    uint mShadowRecordCount;
};

MKT_DECLARE_STRUCTURED_SRV buffers;
MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );

struct VSInput {
    uint mVertexID : SV_VertexID;
    uint mInstanceIndex : SV_InstanceID;
    uint mBaseInstanceIndex : SV_StartInstanceLocation;
};

[shader( "vertex" )]
VSOutput main( VSInput input ) {
    uint instanceIndex = input.mBaseInstanceIndex + input.mInstanceIndex;
    GeometryInstance meshInfo = LoadDrawInstance( parameters.mScene, parameters.mInstances, instanceIndex );

    // The indexed draw supplies the mesh-local index; fetching the index again
    // would both index twice and defeat the intended hardware vertex reuse.
    return MakeShadingVertex( meshInfo, input.mVertexID, LoadBufferValue<CameraInfo>( parameters.mCameraPtr, 0 ) );
}
