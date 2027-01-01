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
// Bits 5 to 7: how much of it has faded ( IsFadedAway ).
static const uint kGeometryFaceFlagsMask = 0xFFu;
static const uint kGeometryAlphaShift = 8;
static const uint kGeometryAlphaMask = 3u << kGeometryAlphaShift;
static const uint kGeometryUnpickableBit = 1u << 10;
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
static const uint kGeometryShadowOnlyBit = 1u << 26; // only light views draw it
static const uint kGeometryLodBit = 1u << 27;        // the vertices are the mesh's own, but for wind and joints: takes a level of detail

static const uint kGeometryVirtualBit = 1u << 28;    // may be drawn as clusters ( VirtualGeometry.slang ) once its mesh has them in memory
static const uint kGeometryMovingBit = 1u << 29;       // was somewhere else a moment ago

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
static const uint kGeometryCullStatisticTriangles = 4; // triangles of what is drawn, at its levels of detail
static const uint kGeometryCullStatisticFullTriangles = 5;// the same with full meshes
static const uint kGeometryCullStatisticCount = 6;
static const uint kGeometryTaskMeshlets = 32;
static const uint kGeometryMaxDispatchGroups = 65535;

static const uint kGeometryCullFrustumBit = 1u << 0;
static const uint kGeometryCullClipPlaneBit = 1u << 1;
static const uint kGeometryCullPositionOnlyBit = 1u << 2;
static const uint kGeometryCullLodBit = 1u << 3;
static const uint kGeometryCullOcclusionBit = 1u << 4;
static const uint kGeometryCullHistoryBit = 1u << 5;
static const uint kGeometryCullOpaqueOnlyBit = 1u << 6;
static const uint kGeometryCullStaticActorsBit = 1u << 7;// camera views: only actors marked Static
static const uint kGeometryCullVirtualBit = 1u << 8;     // leaves out what the view draws as clusters
static const uint kGeometryCullPlantsBit = 1u << 9;      // draws what sways in the wind as clusters, too
static const uint kGeometryCullCardsBit = 1u << 10;      // draws far models as cards ( base/ImpostorShare.slang )
static const uint kGeometryCullStillBit = 1u << 11;      // light views: only what stands still, for maps that are kept
static const uint kGeometryCullMovingBit = 1u << 12;     // light views: only the rest
static const uint kGeometryCullLevelShift = 16;// from here on: the level of mShadowPages

// A draw entry or meshlet job: the instance slot below kGeometryDrawLodShift, the level of detail
// the view's cull chose above it ( GeometryTypes.hh ).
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
    uint64_t mLods;
    uint mInstanceCount;
    uint mFrame;// counts this view's frames
    uint64_t mPartitions;    // GeometryInstancePartition[]
    uint64_t mPartitionSlots;// kGeometryPartitionSize instance slots for each
    uint64_t mImpostors;// GeometryImpostorPlacement[]

    // Virtual geometry.
    uint64_t mVirtualMeshes;
    uint64_t mVirtualNodes;
    uint64_t mVirtualGroups;
    uint64_t mVirtualPages;
    uint64_t mVirtualParts;
    uint64_t mPadding;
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
    uint mLodOffset;
    uint mLodCount;
    uint mMeshletTriangleIds;// meshlet of each original triangle ( meshlet debug view )
    uint mVirtualMesh;       // VirtualMeshRecord + 1; 0 without, or while its coarsest clusters aren't in memory
    uint mFullTriangles;     // of the whole mesh, whichever version of it is here
    uint mMorphOffset;       // its morph targets, in the attributes; 0 without
};

// One level of detail of a mesh; level 0 is the full mesh.
struct GeometryLod {
    uint mFirstIndex;
    uint mIndexCount;
    float mError;       // how far the surface or its texture may be off, in mesh units
    float mScreenHeight;// drawn below this share of the view's height; 0 follows the error
    uint mFirstMeshlet; // in the mesh's meshlet descriptions
    uint mMeshletCount;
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
    uint mImpostor;// GeometryImpostorPlacement + 1; 0 without
    uint mHead;    // a drawn face's head: its matrix in the palette + 1, 0 = still
    uint mHeadForward;// octahedral, before the palette
    uint mHeadUp;
};

// How a mesh stands in the model whose pictures replace it far away. Every mesh of a model goes at the same
// moment, since all measure the model; one of them, the carrier, brings the card.
struct GeometryImpostorPlacement {
    float3 mCenter;// the sphere around the model, in the mesh's space
    float mRadius;
    float4 mRotation;// from the mesh to its model
    uint mImpostor;
    uint mIsCarrier;
    float mScreenHeight;// of the view's height: below it there is only the card
    uint mPadding;
};

// The cards of a view: the arguments of one draw, then an entry each.
static const uint kGeometryImpostorHeaderBytes = 16;
static const uint kGeometryImpostorFadeSteps = 8;// what the entry's top bits count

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
    uint mWidth; // pixels or texels across the view, for the level of detail
    uint mHeight;
    float mLodError;// the largest error allowed, in those pixels
    uint64_t mHiZFrame;
    uint64_t mShadowPages;// ShadowPagesFrame, for a level of the sun's virtual shadow map: only what its drawn pages hold
    uint64_t mHistory;// a camera's: a uint per slot, in which frame it was last visible and its level of detail then
    uint mLeftOutObject;// light views: the actor that casts no shadow, a lamp's own; 0 for none
    uint mForcedLevel;// one more than the level of detail that all take; 0 lets them choose
};

// Up to kGeometryPartitionSize instances that stand near each other, so that a view can leave out all of them at once.
struct GeometryInstancePartition {
    float3 mCenter;
    uint mCount;
    float3 mExtent;
    uint mFlags;
};

static const uint kGeometryPartitionSize = 64;
static const uint kGeometryPartitionUnboundedBit = 1u << 0;// some instance's bounds don't hold every pose

// The partitions that views of a culling pass may see: the arguments of an indirect dispatch with a group for each, how
// many there are, then their entries: the partition below kGeometryPartitionViewShift, the view above.
static const uint kGeometryPartitionHeaderBytes = 16;
static const uint kGeometryPartitionViewShift = 20;
static const uint kGeometryPartitionRow = 128;// groups along x

struct GeometryHiZFrame {
    float4x4 mViewProjection;
    uint2 mDimensions;
    uint mLevelCount;
    uint mEnabled;
    uint mPyramid;
    uint mPadding0;
    uint mPadding1;
    uint mPadding2;
};

struct GeometryMeshletJob {
    uint mInstance;// a draw entry: slot and level of detail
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

// Whether a view that draws clusters draws this instance as such.
bool IsVirtualInstance( GeometryCullView view, GeometryInstanceRecord record, GeometryMeshRecord mesh ) {
    bool isLeftOut = ( record.mFlags & kGeometryWindBit ) != 0 && ( view.mFlags & kGeometryCullPlantsBit ) == 0;
    return ( record.mFlags & kGeometryVirtualBit ) != 0 && mesh.mVirtualMesh != 0 && !isLeftOut;
}

// How far wind moves a vertex at most ( base/Foliage_Helpers.slang ), in the world.
float GetGeometrySway( GeometrySceneRecord scene, GeometryInstanceRecord record ) {
    if ( ( record.mFlags & kGeometryWindBit ) == 0 ) {
        return 0.0;
    }

    float4 motion = LoadBufferValue<GeometryMaterialDeform>( scene.mMaterialDeforms, record.mMaterial * sizeof( GeometryMaterialDeform ) ).mFoliageMotion;
    return 2.0 * ( motion.x * motion.y + motion.z + motion.w ) * record.mScale;
}

// Wind that moves a caster by less than this many texels counts as none for maps that are kept.
static const float kStillSwayTexels = 2.0;

/** Whether a light view leaves a caster out: a lamp its own actor, a map of what stands still what moves, and the other way round. */
bool IsCasterLeftOut( GeometrySceneRecord scene, GeometryCullView view, GeometryInstanceRecord record ) {
    if ( view.mLeftOutObject != 0 && record.mObjectID == view.mLeftOutObject ) {
        return true;
    }

    uint kinds = view.mFlags & ( kGeometryCullStillBit | kGeometryCullMovingBit );
    if ( kinds == 0 ) {
        return false;
    }

    float texel = 2.0 / ( float( view.mWidth ) * length( view.mViewProjection[0].xyz ) );
    bool moves = ( record.mFlags & kGeometryMovingBit ) != 0 || ( record.mFlags & kGeometryCullableBit ) == 0 || record.mPalette != 0 ||
        record.mDeformation != 0 || GetGeometrySway( scene, record ) >= texel * kStillSwayTexels;
    return moves != ( kinds == kGeometryCullMovingBit );
}

/** The instance slot of a thread, whose group stands for an entry of a partition list. False where there is none. */
bool LoadPartitionSlot( GeometrySceneRecord scene, uint64_t list, uint3 group, uint lane, out uint slot, out uint view ) {
    uint index = group.y * kGeometryPartitionRow + group.x;
    slot = 0;
    view = 0;
    if ( index >= LoadBufferValue<uint>( list, 12 ) ) {
        return false;
    }

    uint entry = LoadBufferValue<uint>( list, kGeometryPartitionHeaderBytes + index * sizeof( uint ) );
    uint partition = entry & ( ( 1u << kGeometryPartitionViewShift ) - 1 );
    view = entry >> kGeometryPartitionViewShift;
    if ( lane >= LoadBufferValue<GeometryInstancePartition>( scene.mPartitions, partition * sizeof( GeometryInstancePartition ) ).mCount ) {
        return false;
    }

    slot = LoadBufferValue<uint>( scene.mPartitionSlots, ( partition * kGeometryPartitionSize + lane ) * sizeof( uint ) );
    return true;
}
