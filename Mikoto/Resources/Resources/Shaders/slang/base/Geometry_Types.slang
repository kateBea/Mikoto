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

// Scene geometry records, mirrored field for field from Core/GeometryTypes.hh.
//
//   scene record -> instance record ( slot ) -> mesh record, transform rows, material
//
// A draw reaches its instances through the view's instance list: slot = list[ firstInstance
// + instanceID ]. Everything else hangs off the slot.

#pragma once

#include "Base.slang"
#include "BufferReference.slang"

// GeometryInstanceRecord::mFlags. The low byte is the face-flag layout of MaterialFrontFacing.
static const uint kGeometryDoubleSidedBit = 1u << 0;
static const uint kGeometryMirroredBit = 1u << 1;
static const uint kGeometryDebugShift = 2;
static const uint kGeometryDebugMask = 3u << kGeometryDebugShift;
static const uint kGeometryCoverageAttributesBit = 1u << 4;
static const uint kGeometryFaceFlagsMask = 0xFFu;
static const uint kGeometryAlphaShift = 8;
static const uint kGeometryAlphaMask = 3u << kGeometryAlphaShift;
static const uint kGeometryHighlightedBit = 1u << 10;
static const uint kGeometryCullableBit = 1u << 11;
static const uint kGeometryStaticBit = 1u << 12;
static const uint kGeometryWindBit = 1u << 13;
static const uint kGeometryLiveBit = 1u << 14;
// A mesh decal: drawn with the blended instances over the surface beneath it, pulled toward the
// eye in depth ( ApplyMeshDecalBias ), and left out of shadow views.
static const uint kGeometryDecalMeshBit = 1u << 15;
// How far a mesh decal is pulled toward the eye: 1 mm per metre of view distance, at least 0.5 mm.
static const float kMeshDecalRelativePull = 1e-3;
static const float kMeshDecalMinimumPull = 5e-4;
// The decal layers the instance receives ( scene::kDecalLayer*, base/Decal_Helpers ); 0 takes no decals.
static const uint kGeometryDecalLayerShift = 16;
static const uint kGeometryDecalLayerMask = 0xFFu;
// A mesh decal drawn into the DBuffer ( DecalMeshId_Vert ) instead of by the camera passes.
static const uint kGeometryDecalBufferBit = 1u << 24;
static const uint kGeometryActorStaticBit = 1u << 25;// the actor is marked Static
// The depth prepass carries the decal layers in its face flags from this bit ( ZPass_Frag ).
static const uint kDepthDecalLayerShift = 16;

static const uint kGeometryClassOpaque = 0;
static const uint kGeometryClassMask = 1;
static const uint kGeometryClassBlend = 2;
static const uint kGeometryClassCount = 3;

static const uint kGeometryInvalidIndex = 0xFFFFFFFFu;
static const uint kGeometryCullGroupSize = 64;

// Camera culling counters ( u32 each, GeometryCullCounts on the C++ side ).
static const uint kGeometryCullStatisticCandidates = 0;// live instances tested
static const uint kGeometryCullStatisticInside = 1;    // inside the view frustum
static const uint kGeometryCullStatisticOccluded = 2;  // inside, hidden by the Hi-Z
static const uint kGeometryCullStatisticVisible = 3;   // drawn
static const uint kGeometryCullStatisticCount = 4;
static const uint kGeometryHiZMaxLevels = 16;
static const uint kGeometryTaskMeshlets = 32;
static const uint kGeometryMaxDispatchGroups = 65535;
static const uint kGeometryMaxBones = 512;// asset::kMaxBonesPerMesh

static const uint kGeometryCullFrustumBit = 1u << 0;
static const uint kGeometryCullClipPlaneBit = 1u << 1;
static const uint kGeometryCullPositionOnlyBit = 1u << 2;
static const uint kGeometryCullShadowLodBit = 1u << 3;
static const uint kGeometryCullOcclusionBit = 1u << 4;
static const uint kGeometryCullHistoryBit = 1u << 5;
static const uint kGeometryCullOpaqueOnlyBit = 1u << 6;
static const uint kGeometryCullStaticActorsBit = 1u << 7;// camera views: only actors marked Static

// A light view's draw entry: the instance slot below kGeometryDrawLodShift, the static caster's
// shadow LOD above it ( GeometryTypes.hh ).
static const uint kGeometryDrawLodShift = 29;
static const uint kGeometryDrawSlotMask = ( 1u << kGeometryDrawLodShift ) - 1;

static const uint kGeometryVisibilityMeshletBit = 1u << 31;
static const uint kGeometryVisibilityTriangleBits = 7;
static const uint kGeometryVisibilityTriangleMask = ( 1u << kGeometryVisibilityTriangleBits ) - 1u;

struct GeometrySceneRecord {
    uint64_t mInstances;
    uint64_t mTransforms;
    uint64_t mMeshes;
    uint64_t mAttributes;
    uint64_t mIndices;
    uint64_t mMeshlets;
    uint64_t mMaterials;
    uint64_t mMaterialDeforms;
    uint64_t mPalettes;
    uint64_t mDeformation;
    uint64_t mWind;
    uint64_t mShadowLods;
    uint mInstanceCount;
    uint mWindEnabled;
    uint2 mPadding;
};

struct GeometryMeshRecord {
    float3 mCenter;
    uint mVertexCount;
    float3 mExtent;
    uint mFirstIndex;
    uint mIndexCount;
    uint mPositionOffset;
    uint mNormalOffset;
    uint mColorOffset;
    uint mUv0Offset;
    uint mUv1Offset;
    uint mJoints0Offset;
    uint mWeights0Offset;
    uint mJoints1Offset;
    uint mWeights1Offset;
    uint mMeshletCount;
    uint mMeshletDescriptions;
    uint mMeshletVertices;
    uint mMeshletTriangles;
    uint mShadowLodOffset;
    uint mShadowLodCount;
    uint mMeshletTriangleIds;// meshlet of each original triangle ( meshlet debug view )
    uint3 mPadding;
};

struct GeometryShadowLod {
    uint mFirstIndex;
    uint mIndexCount;
    float mError;
    uint mPadding;
};

struct GeometryInstanceRecord {
    uint mMesh;
    uint mMaterial;
    uint mObjectID;
    uint mFlags;
    uint mPalette;
    uint mDeformation;
    uint mWind;
    uint mCameraDraw;
    float3 mCenter;
    uint mLightDraw;
    float3 mExtent;
    float mScale;
};

struct GeometryMaterialDeform {
    float4 mFoliageMotion;
    float4 mFoliageShape;
};

struct GeometryDrawRecord {
    uint mIndexCount;
    uint mFirstIndex;
    int mVertexOffset;
    uint mFirstInstance;
    uint mCapacity;
    uint mClass;
    uint mMesh;
    uint mPadding;
};

struct GeometryCullView {
    float4 mPlanes[7];
    float4x4 mViewProjection;
    uint mFlags;
    uint mShadowResolution;
    float mShadowError;
    uint mPadding0;
    uint64_t mHiZFrame;
    uint64_t mPadding1;
};

struct GeometryHiZFrame {
    float4x4 mViewProjection;
    uint2 mDimensions;
    uint mLevelCount;
    uint mEnabled;
    uint mLevels[kGeometryHiZMaxLevels];
};

struct GeometryMeshletJob {
    uint mInstance;
    uint mFirstMeshlet;
};

// A class region of the meshlet jobs: the task dispatch arguments and what the task shader
// needs to cull, followed by the jobs themselves.
struct GeometryJobHeader {
    uint mGroupsX;
    uint mGroupsY;
    uint mGroupsZ;
    uint mJobCount;
    uint64_t mCullView;// GeometryCullView: frustum planes and Hi-Z frame
    uint mFlags;       // kGeometryJobHiZBit
    uint mPadding;
};

static const uint kGeometryJobHeaderBytes = 32;
static const uint kGeometryJobHiZBit = 1u << 0;

uint64_t GetGeometryJobRegionBytes( uint capacity ) {
    return kGeometryJobHeaderBytes + uint64_t( capacity ) * sizeof( GeometryMeshletJob );
}

// The five words of a native indexed indirect draw.
struct DrawIndexedIndirectCommand {
    uint mIndexCount;
    uint mInstanceCount;
    uint mFirstIndex;
    int mVertexOffset;
    uint mFirstInstance;
};

GeometrySceneRecord LoadGeometryScene( uint64_t scene ) {
    return LoadBufferValue<GeometrySceneRecord>( scene, 0 );
}

GeometryInstanceRecord LoadGeometryInstanceRecord( GeometrySceneRecord scene, uint slot ) {
    return LoadBufferValue<GeometryInstanceRecord>( scene.mInstances, slot * sizeof( GeometryInstanceRecord ) );
}

GeometryMeshRecord LoadGeometryMeshRecord( GeometrySceneRecord scene, uint mesh ) {
    return LoadBufferValue<GeometryMeshRecord>( scene.mMeshes, mesh * sizeof( GeometryMeshRecord ) );
}

// Object-to-world from the slot's three stored rows.
float4x4 LoadGeometryTransform( GeometrySceneRecord scene, uint slot ) {
    uint offset = slot * 3 * sizeof( float4 );
    float4 row0 = LoadBufferValue<float4>( scene.mTransforms, offset );
    float4 row1 = LoadBufferValue<float4>( scene.mTransforms, offset + sizeof( float4 ) );
    float4 row2 = LoadBufferValue<float4>( scene.mTransforms, offset + 2 * sizeof( float4 ) );

    return float4x4( row0, row1, row2, float4( 0, 0, 0, 1 ) );
}

uint GetGeometryAlphaMode( uint flags ) {
    return ( flags & kGeometryAlphaMask ) >> kGeometryAlphaShift;
}

uint GetGeometryFaceFlags( uint flags ) {
    return flags & kGeometryFaceFlagsMask;
}

uint GetGeometryDecalLayers( uint flags ) {
    return ( flags >> kGeometryDecalLayerShift ) & kGeometryDecalLayerMask;
}

// A DBuffer mesh decal receives no decals: its layer bits hold the decal channels it writes.
uint GetGeometryDecalMeshChannels( uint flags ) {
    return GetGeometryDecalLayers( flags );
}
