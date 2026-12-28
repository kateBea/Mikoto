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

// One drawn instance, gathered from the scene tables into registers:
//
//   slot      = instances[ firstInstance + instanceID ]
//   record    = scene.instances[ slot ]                 mesh, material, flags
//   transform = scene.transforms[ slot ]                object-to-world rows
//   mesh      = scene.meshes[ record.mesh ]             stream offsets, index range, meshlets
//
// Only the members a shader reads are loaded; the rest are dead code.

#pragma once

#include "AnimeShading.slang"
#include "Geometry_Types.slang"
#include "SurfaceGuides.slang"
#include "VirtualGeometry.slang"

struct GeometryInstance {
    float4x4 mTransform;
    uint mSlot;
    uint mMesh;
    uint mMaterialIndex;
    uint mObjectID;
    uint mFlags;
    uint mFaceFlags; // low byte of mFlags: MaterialFrontFacing / MaterialBackfaceDiscard
    uint mAlphaMode; // AlphaMode*
    uint mSkinningMatricesID;// first palette matrix + 1, 0 = bind pose
    uint64_t mPalettes;      // float4x4: every palette packed, a range per skin
    uint64_t mAttributes;    // attribute arena: the offsets below are bytes into it
    uint64_t mSkinnedPositions;// deformation cache positions ( float4 ), 0 = arena positions
    uint64_t mSkinnedNormals;
    float4 mFoliageMotion;   // zero unless wind deforms this instance in this view
    float4 mFoliageShape;
    float4 mFoliageWind;
    uint mPositionOffset;
    uint mNormalOffset;
    uint mColorOffset;
    uint mUv0Offset;
    uint mUv1Offset;
    uint mJoints0Offset;
    uint mWeights0Offset;
    uint mJoints1Offset;
    uint mWeights1Offset;
    uint mVertexCount;
    uint mFirstIndex;
    uint mIndexCount;
    uint mLod;               // the level of detail this draw shows
    uint mFirstTriangle;     // of that level, counted from the mesh's first index
    uint mMeshletEnd;        // one past the last meshlet of that level
    uint mMeshletDescriptions;// bytes into the meshlet arena
    uint mMeshletVertices;
    uint mMeshletTriangles;
    uint mMeshletTriangleIds;
    uint64_t mMeshlets;       // meshlet arena
    uint64_t mIndices;        // index arena
    float3 mLocalCenter;
    float3 mLocalExtent;
    VirtualClusterView mVirtual;// set where vertices are a cluster's instead of the mesh's
};

GeometryLod LoadGeometryLod( GeometrySceneRecord scene, GeometryMeshRecord mesh, uint lod ) {
    return LoadBufferValue<GeometryLod>( scene.mLods, ( mesh.mLodOffset + lod ) * sizeof( GeometryLod ) );
}

GeometryInstance LoadGeometryInstance( GeometrySceneRecord scene, uint slot, uint lod = 0 ) {
    GeometryInstanceRecord record = LoadGeometryInstanceRecord( scene, slot );
    GeometryMeshRecord mesh = LoadGeometryMeshRecord( scene, record.mMesh );

    GeometryInstance instance;
    instance.mTransform = LoadGeometryTransform( scene, slot );
    instance.mSlot = slot;
    instance.mMesh = record.mMesh;
    instance.mMaterialIndex = record.mMaterial;
    instance.mObjectID = record.mObjectID;
    instance.mFlags = record.mFlags;
    instance.mFaceFlags = GetGeometryFaceFlags( record.mFlags );
    instance.mAlphaMode = GetGeometryAlphaMode( record.mFlags );
    instance.mSkinningMatricesID = record.mPalette;
    instance.mPalettes = scene.mPalettes;
    instance.mAttributes = scene.mAttributes;

    instance.mSkinnedPositions = 0;
    instance.mSkinnedNormals = 0;

    if ( record.mDeformation != 0 ) {
        uint64_t positions = scene.mDeformation + uint64_t( record.mDeformation - 1 ) * sizeof( float4 );
        instance.mSkinnedPositions = positions;
        instance.mSkinnedNormals = positions + uint64_t( mesh.mVertexCount ) * sizeof( float4 );
    }

    instance.mFoliageMotion = 0;
    instance.mFoliageShape = 0;
    instance.mFoliageWind = 0;

    if ( ( record.mFlags & kGeometryWindBit ) != 0 && record.mWind != 0 ) {
        GeometryMaterialDeform deform = LoadBufferValue<GeometryMaterialDeform>( scene.mMaterialDeforms, record.mMaterial * sizeof( GeometryMaterialDeform ) );
        instance.mFoliageMotion = deform.mFoliageMotion;
        instance.mFoliageShape = deform.mFoliageShape;
        instance.mFoliageWind = LoadBufferValue<float4>( scene.mWind, ( record.mWind - 1 ) * sizeof( float4 ) );
    }

    instance.mPositionOffset = mesh.mPositionOffset;
    instance.mNormalOffset = mesh.mNormalOffset;
    instance.mColorOffset = mesh.mColorOffset;
    instance.mUv0Offset = mesh.mUv0Offset;
    instance.mUv1Offset = mesh.mUv1Offset;
    instance.mJoints0Offset = mesh.mJoints0Offset;
    instance.mWeights0Offset = mesh.mWeights0Offset;
    instance.mJoints1Offset = mesh.mJoints1Offset;
    instance.mWeights1Offset = mesh.mWeights1Offset;
    instance.mVertexCount = mesh.mVertexCount;
    instance.mFirstIndex = mesh.mFirstIndex;
    instance.mIndexCount = mesh.mIndexCount;
    instance.mLod = lod;
    instance.mFirstTriangle = 0;
    instance.mMeshletEnd = mesh.mMeshletCount;

    if ( lod != 0 ) {
        GeometryLod level = LoadGeometryLod( scene, mesh, lod );
        instance.mFirstTriangle = ( level.mFirstIndex - mesh.mFirstIndex ) / 3;
        instance.mMeshletEnd = level.mFirstMeshlet + level.mMeshletCount;
    }

    instance.mMeshletDescriptions = mesh.mMeshletDescriptions;
    instance.mMeshletVertices = mesh.mMeshletVertices;
    instance.mMeshletTriangles = mesh.mMeshletTriangles;
    instance.mMeshletTriangleIds = mesh.mMeshletTriangleIds;
    instance.mMeshlets = scene.mMeshlets;
    instance.mIndices = scene.mIndices;
    instance.mLocalCenter = mesh.mCenter;
    instance.mLocalExtent = mesh.mExtent;
    instance.mVirtual = ( VirtualClusterView )0;

    return instance;
}

/** The head of a drawn face, posed as the frame shows it: the ball around it is as wide as the mesh. */
AnimeHead LoadAnimeHead( GeometrySceneRecord scene, uint slot ) {
    GeometryInstanceRecord record = LoadGeometryInstanceRecord( scene, slot );
    GeometryMeshRecord mesh = LoadGeometryMeshRecord( scene, record.mMesh );
    float4x4 place = LoadGeometryTransform( scene, slot );

    if ( record.mPalette != 0 && record.mHead != 0 ) {
        place = mul( place, LoadBufferValue<float4x4>( scene.mPalettes, uint64_t( record.mPalette + record.mHead - 2 ) * sizeof( float4x4 ) ) );
    }

    AnimeHead head;
    head.mCenter = mul( place, float4( mesh.mCenter, 1.0 ) ).xyz;
    head.mForward = normalize( mul( ( float3x3 )place, UnpackDirection( record.mHeadForward ) ) );
    head.mUp = normalize( mul( ( float3x3 )place, UnpackDirection( record.mHeadUp ) ) );
    head.mRadius = length( mul( ( float3x3 )place, float3( mesh.mExtent.x, 0.0, 0.0 ) ) );
    return head;
}

/** An instance whose vertices are those of one of its clusters. */
GeometryInstance LoadVirtualInstance( GeometrySceneRecord scene, uint slot, uint group, uint cluster ) {
    GeometryInstance instance = LoadGeometryInstance( scene, slot );
    instance.mVirtual = LoadVirtualClusterView( scene, LoadGeometryMeshRecord( scene, instance.mMesh ).mVirtualMesh - 1, group, cluster );
    return instance;
}

/** What a pixel of the visibility buffer shows: vertices and triangles are those of its mesh or its cluster. */
GeometryInstance LoadVisibleInstance( GeometrySceneRecord scene, uint slot, uint triangle ) {
    if ( IsVirtualTriangle( triangle ) ) {
        return LoadVirtualInstance( scene, slot, GetVirtualTriangleGroup( triangle ), GetVirtualTriangleCluster( triangle ) );
    }

    return LoadGeometryInstance( scene, slot );
}

// The instance slot a draw's instance reads: its place in the stream's instance list.
uint GetGeometryDrawSlot( uint64_t instances, uint drawInstance ) {
    return LoadBufferValue<uint>( instances, drawInstance * sizeof( uint ) ) & kGeometryDrawSlotMask;
}

// The level of detail the view's cull chose for the draw's instance; 0 is the full mesh.
uint GetGeometryDrawLod( uint64_t instances, uint drawInstance ) {
    return LoadBufferValue<uint>( instances, drawInstance * sizeof( uint ) ) >> kGeometryDrawLodShift;
}

// How far a caster drawn at level @p lod may stand off the full-detail surface, in world
// units. meshoptimizer's absolute error is the largest distance of the simplified surface from
// the original, in mesh units; the instance's largest axis scale bounds it in the world:
//
//   e_world = e_mesh * max( |M x|, |M y|, |M z| )
//
// https://github.com/zeux/meshoptimizer#simplification
float GetGeometryLodError( GeometrySceneRecord scene, GeometryInstance instance, uint lod ) {
    if ( lod == 0 ) {
        return 0.0;
    }

    GeometryMeshRecord mesh = LoadGeometryMeshRecord( scene, instance.mMesh );
    GeometryLod record = LoadGeometryLod( scene, mesh, lod );

    return record.mError * LoadGeometryInstanceRecord( scene, instance.mSlot ).mScale;
}

// The instance of a draw entry or meshlet job, at the level of detail chosen for it.
GeometryInstance LoadGeometryEntry( GeometrySceneRecord scene, uint entry ) {
    return LoadGeometryInstance( scene, entry & kGeometryDrawSlotMask, entry >> kGeometryDrawLodShift );
}

GeometryInstance LoadDrawInstance( uint64_t scene, uint64_t instances, uint drawInstance ) {
    return LoadGeometryEntry( LoadGeometryScene( scene ), LoadBufferValue<uint>( instances, drawInstance * sizeof( uint ) ) );
}

// Mesh-local vertex indices of one triangle of the instance's mesh. The levels of detail follow
// the full mesh in the index arena, so their triangles go on counting from it.
uint3 LoadGeometryTriangle( GeometryInstance instance, uint triangle ) {
    if ( instance.mVirtual.mPage != 0 ) {
        return LoadVirtualTriangle( instance.mVirtual, triangle & ( kVirtualMaxTriangles - 1 ) );
    }

    return LoadBufferValue<uint3>( instance.mIndices, ( instance.mFirstIndex + triangle * 3 ) * sizeof( uint ) );
}
