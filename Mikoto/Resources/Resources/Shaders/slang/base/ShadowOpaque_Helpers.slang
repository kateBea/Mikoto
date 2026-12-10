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

// Pull mesh geometry and transform it into the selected shadow-map view. Instance transforms,
// skinning and foliage deformation must agree with the color/depth passes.

#pragma once

#include "Base.slang"
#include "Material_Helpers.slang"
#include "Memory_Helpers.slang"
#include "ShadowMap_Helpers.slang"
#include "Foliage_Helpers.slang"

struct ShadowOpaqueOutput {
    float4 mPosition : SV_Position;
    float3 mWorldPosition : TEXCOORD0;
    nointerpolation float4 mLightPositionRange : TEXCOORD1;
    nointerpolation int mLightType : TEXCOORD2;
    nointerpolation uint mFaceFlags : TEXCOORD3;
};

struct ShadowOpaqueDirectionalOutput {
    float4 mPosition : SV_Position;
    nointerpolation uint mFaceFlags : TEXCOORD0;
};

ShadowOpaqueDirectionalOutput GetOpaqueDirectionalShadowOutput( float4 position, uint instance, ShadowDrawParams draw ) {
    // Directional depth is already the rasterizer's projected z. Export no
    // world position, radial-depth metadata or material/coverage attributes.
    MeshGeometryInfo mesh = LoadMeshGeometry( draw.mGeometry, instance );
    float4 world = mul( mesh.mTransform, position );
    world.xyz = DeformFoliagePosition( world.xyz, mesh );
    float4x4 viewProjection = LoadBufferValue<float4x4>( draw.mRecords,
        draw.mRecord * sizeof( ShadowRecord ) + draw.mFace * sizeof( float4x4 ) );
    ShadowOpaqueDirectionalOutput output;
    output.mPosition = mul( viewProjection, world );
    output.mFaceFlags = mesh.mFaceFlags;
    return output;
}

ShadowOpaqueOutput GetOpaqueShadowOutput( float4 position, uint instance, ShadowDrawParams draw ) {
    // Position storage and static/cached selection are known before this read.
    // The mesh record supplies only transform, winding and foliage deformation;
    // no member of it determines the address of the preceding position fetch.
    MeshGeometryInfo mesh = LoadMeshGeometry( draw.mGeometry, instance );
    float4 world = mul( mesh.mTransform, position );
    world.xyz = DeformFoliagePosition( world.xyz, mesh );

    float4x4 viewProjection = LoadBufferValue<float4x4>( draw.mRecords, draw.mRecord * sizeof( ShadowRecord ) + draw.mFace * sizeof( float4x4 ) );
    ShadowMetadata light = LoadBufferValue<ShadowMetadata>( draw.mRecords, draw.mRecord * sizeof( ShadowRecord ) + ShadowMetadataOffset );

    ShadowOpaqueOutput output;
    output.mPosition = mul( viewProjection, world );
    output.mWorldPosition = world.xyz;
    output.mLightPositionRange = light.mPositionRange;
    output.mLightType = light.mLightType;
    output.mFaceFlags = mesh.mFaceFlags;
    return output;
}
