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
#include "Foliage_Helpers.slang"
#include "Material_Helpers.slang"
#include "Memory_Helpers.slang"
#include "ShadowMap_Helpers.slang"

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

// A static caster drawn at a simplified level may stand up to that LOD's error off the
// surface it replaces, above it as often as below. A few millimetres of depth bias cannot cover
// centimetres of error, so a coarse road would shadow itself. Moved that far away from the light,
// the caster can no longer cover the full-detail receiver it stands for; the cost is at most the
// same distance of light at the contact, and SelectLod keeps the error under half a texel.
float GetShadowLodStandOff( ShadowDrawParams draw, uint instance, GeometryInstance mesh ) {
    return GetGeometryLodError( LoadGeometryScene( draw.mScene ), mesh, GetGeometryDrawLod( draw.mInstances, instance ) );
}

// clip = ViewProjection_face * foliage( M p ). Directional depth is already the rasterizer's
// projected z, so this exports no world position, radial-depth metadata or material/coverage
// attributes.
ShadowOpaqueDirectionalOutput GetOpaqueDirectionalShadowOutput( float4 position, GeometryInstance mesh, float standOff, ShadowDrawParams draw ) {
    float4 world = mul( mesh.mTransform, position );
    world.xyz = DeformFoliagePosition( world.xyz, mesh );

    float4x4 viewProjection = LoadBufferValue<float4x4>( draw.mRecords,
        draw.mRecord * sizeof( ShadowRecord ) + draw.mFace * sizeof( float4x4 ) );

    ShadowOpaqueDirectionalOutput output;
    output.mPosition = mul( viewProjection, world );
    output.mFaceFlags = mesh.mFaceFlags;

    // Orthographic cascade: z = row_2 . p + c with w = 1, so depth grows by |row_2| per metre
    // away from the light. Never clamped per vertex: a vertex clamped to the far plane bends
    // the depth its whole triangle interpolates ( a 3 km ground of two triangles turned into
    // a caster over the scene ); the rasterizer clips what passes the far plane.
    output.mPosition.z += standOff * length( viewProjection[2].xyz );

    return output;
}

ShadowOpaqueDirectionalOutput GetOpaqueDirectionalShadowOutput( float4 position, uint instance, ShadowDrawParams draw ) {
    GeometryInstance mesh = LoadDrawInstance( draw.mScene, draw.mInstances, instance );
    return GetOpaqueDirectionalShadowOutput( position, mesh, GetShadowLodStandOff( draw, instance, mesh ), draw );
}

// Point and spot lights also export the world position and light record: their fragment
// shader writes the radial distance to the light, divided by its range, as depth.
ShadowOpaqueOutput GetOpaqueShadowOutput( float4 position, GeometryInstance mesh, float standOff, ShadowDrawParams draw ) {
    float4 world = mul( mesh.mTransform, position );
    world.xyz = DeformFoliagePosition( world.xyz, mesh );

    float4x4 viewProjection = LoadBufferValue<float4x4>( draw.mRecords, draw.mRecord * sizeof( ShadowRecord ) + draw.mFace * sizeof( float4x4 ) );
    ShadowMetadata light = LoadBufferValue<ShadowMetadata>( draw.mRecords, draw.mRecord * sizeof( ShadowRecord ) + ShadowMetadataOffset );

    // Radial depth: away from the light is along the ray from it.
    float3 fromLight = world.xyz - light.mPositionRange.xyz;
    float lightDistance = length( fromLight );

    if ( standOff > 0.0 && lightDistance > 0.0 ) {
        world.xyz += fromLight * ( standOff / lightDistance );
    }

    ShadowOpaqueOutput output;
    output.mPosition = mul( viewProjection, world );
    output.mWorldPosition = world.xyz;
    output.mLightPositionRange = light.mPositionRange;
    output.mLightType = light.mLightType;
    output.mFaceFlags = mesh.mFaceFlags;

    return output;
}

ShadowOpaqueOutput GetOpaqueShadowOutput( float4 position, uint instance, ShadowDrawParams draw ) {
    // Position storage and static/cached selection are known before this read.
    // The mesh record supplies only transform, winding and foliage deformation;
    // no member of it determines the address of the preceding position fetch.
    GeometryInstance mesh = LoadDrawInstance( draw.mScene, draw.mInstances, instance );
    return GetOpaqueShadowOutput( position, mesh, GetShadowLodStandOff( draw, instance, mesh ), draw );
}
