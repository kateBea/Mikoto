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

// Which clusters a view draws ( VirtualCulling in Passes/VirtualCulling.hh ):
//
//   instances -> roots of their trees -> nodes, a round per depth -> groups -> clusters -> a list for each view and class
//
// Every list has a head with the arguments of the indirect work over it. With occlusion there are two phases: the first tests
// against the last frame's depth and keeps aside what that hides; the second tests those again, against the depth that the
// first has drawn. After vk_lod_clusters:
// https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/raster_twopass_culling.md

#pragma once

#include "ActorMask_Helpers.slang"
#include "GeometryCulling.slang"
#include "Geometry_Helpers.slang"
#include "Memory_Helpers.slang"

static const uint kVirtualRounds = 10;// deep enough for the trees over 16^4 parts and 16^4 groups of a block, and one more for those tested again
static const uint kVirtualGroupRow = 128;
static const uint kVirtualMeshRow = 256;

// The heads of the lists, 16 bytes each: three numbers of groups, then how many entries were wanted. First those that
// lead to the clusters, in a buffer of their own, since a pass can't take its arguments from what it writes:
static const uint kVirtualHeadNodes = 0;// per phase, per round
static const uint kVirtualHeadGroups = 2 * kVirtualRounds;// per phase
static const uint kVirtualHeadCount = kVirtualHeadGroups + 2;

// Then those of the clusters.
static const uint kVirtualDrawLater = 0;// what waits for the second phase
static const uint kVirtualDrawStatistics = 1;// triangles and clusters drawn
static const uint kVirtualDrawLists = 2;// per phase, view and class
static const uint kVirtualHeadBytes = 16;

// The list after those of the opaque and the mask class.
static const uint kVirtualClassSmall = 2;

// VirtualCullFrame::mFlags
static const uint kVirtualCullLightBit = 1u << 0;// views of lights, which also see what only casts a shadow

// An entry's first number: the instance slot below, the view above.
static const uint kVirtualViewShift = 20;
static const uint kVirtualSlotMask = ( 1u << kVirtualViewShift ) - 1;

// In a node entry: the node itself is to be tested, not its children.
static const uint kVirtualRetestBit = 1u << 31;

// And then: the node is one of a part's block, with the part above the block's node.
static const uint kVirtualPartNodeBit = 1u << 30;
static const uint kVirtualPartNodeShift = 14;

struct VirtualCullView {
    GeometryCullView mView;
    float4 mEye;// position and 1, or the direction of a view without perspective and 0
    float mPixelScale;// pixels that a length of 1 covers at distance 1, or anywhere without perspective
    uint mSkipsTurned;// leaves out clusters that face away
    uint64_t mPreviousHiZ;// GeometryHiZFrame of the last frame; 0 without
};

struct VirtualCullFrame {
    uint64_t mScene;
    uint64_t mViews;   // VirtualCullView[]
    uint64_t mNodes;   // three parts: rounds in turn, then what waits for the second phase
    uint64_t mGroups;
    uint64_t mClusters;// the lists, then what waits for the second phase
    uint64_t mHeads;
    uint64_t mDraws;   // the clusters' heads
    uint64_t mWanted;  // a bit for each group of the world that some view would use
    uint mNodeCapacity;// of each part
    uint mGroupCapacity;
    uint mClusterCapacity;// of each list
    uint mLaterCapacity;
    uint mViewCount;
    uint mPadding0;
    uint mPhases;
    uint mGroupCount;// bits of mWanted
    uint mFlags;
    uint mListsPerView;// opaque and mask, then small clusters if they are drawn on their own
    float mSmallSize;// pixels across below which an opaque cluster is small; 0 for none
    uint mPadding1;
    uint64_t mPartitions;// those of the instances that some view may see
    uint64_t mMarks;// a number per instance slot ( LoadActorMark ): only those above 0 are drawn, whatever their card or visibility; 0 for all
};

struct VirtualCullParameters {
    uint64_t mFrame;
    uint mPhase;
    uint mRound;
};

uint GetVirtualList( VirtualCullFrame frame, uint phase, uint view, uint geometryClass ) {
    return ( phase * frame.mViewCount + view ) * frame.mListsPerView + geometryClass;
}

uint GetVirtualNodePart( uint phase, uint round ) {
    return phase == 1 && round == 0 ? 2 : round & 1;
}

uint64_t GetVirtualHead( uint64_t heads, uint head ) {
    return heads + head * kVirtualHeadBytes;
}

// The next place of a list. Where there is one, the list's indirect arguments make room for it: rows of groups along y.
bool TakeVirtualPlace( uint64_t head, uint capacity, uint row, out uint place ) {
    place = InterlockedAddBufferUint( head, 12, 1u );
    if ( place >= capacity ) {
        return false;
    }

    if ( row != 0 ) {
        InterlockedMaxBufferUint( head, 4, place / row + 1 );
    }

    return true;
}

void PushVirtualNode( VirtualCullFrame frame, uint phase, uint round, uint2 entry ) {
    uint place;
    if ( TakeVirtualPlace( GetVirtualHead( frame.mHeads, kVirtualHeadNodes + phase * kVirtualRounds + round ), frame.mNodeCapacity, 0, place ) ) {
        StoreBufferValue<uint2>( frame.mNodes, ( GetVirtualNodePart( phase, round ) * frame.mNodeCapacity + place ) * sizeof( uint2 ), entry );
    }
}

void PushVirtualGroup( VirtualCullFrame frame, uint phase, uint2 entry ) {
    uint place;
    if ( TakeVirtualPlace( GetVirtualHead( frame.mHeads, kVirtualHeadGroups + phase ), frame.mGroupCapacity, kVirtualGroupRow, place ) ) {
        StoreBufferValue<uint2>( frame.mGroups, place * sizeof( uint2 ), entry );
    }
}

void PushVirtualCluster( VirtualCullFrame frame, uint phase, uint view, uint geometryClass, uint2 entry, uint triangles ) {
    uint list = GetVirtualList( frame, phase, view, geometryClass );
    uint place;
    if ( TakeVirtualPlace( GetVirtualHead( frame.mDraws, kVirtualDrawLists + list ), frame.mClusterCapacity, kVirtualMeshRow, place ) ) {
        StoreBufferValue<uint2>( frame.mClusters, ( list * frame.mClusterCapacity + place ) * sizeof( uint2 ), entry );
        InterlockedAddBufferUint( GetVirtualHead( frame.mDraws, kVirtualDrawStatistics ), 0, triangles );
        InterlockedAddBufferUint( GetVirtualHead( frame.mDraws, kVirtualDrawStatistics ), 4, 1u );
    }
}

uint GetVirtualLaterStart( VirtualCullFrame frame ) {
    return frame.mListsPerView * frame.mPhases * frame.mViewCount * frame.mClusterCapacity;
}

void KeepVirtualCluster( VirtualCullFrame frame, uint2 entry ) {
    uint place;
    if ( TakeVirtualPlace( GetVirtualHead( frame.mDraws, kVirtualDrawLater ), frame.mLaterCapacity, 0, place ) ) {
        StoreBufferValue<uint2>( frame.mClusters, ( GetVirtualLaterStart( frame ) + place ) * sizeof( uint2 ), entry );
    }
}

void WantVirtualGroup( VirtualCullFrame frame, uint index ) {
    InterlockedOrBufferUint( frame.mWanted, index / 32 * 4, 1u << ( index % 32 ) );
}

// Nodes keep a little more than they must: only the clusters' pass decides, where both of its tests are rounded alike.
static const float kVirtualNodeMargin = 0.999;

/** Pixels that an error covers, for the nearest point of the sphere it may be at. */
float GetVirtualError( VirtualCullView view, float4x4 transform, float scale, float3 center, float radius, float error ) {
    precise float distance = 1.0;
    if ( view.mEye.w != 0.0 ) {
        distance = max( length( mul( transform, float4( center, 1.0 ) ).xyz - view.mEye.xyz ) - radius * scale, 1e-3 );
    }

    precise float pixels = error * scale * view.mPixelScale / distance;
    return pixels;
}

bool IsInsideVirtualView( VirtualCullView view, float3 center, float3 extent ) {
    return IsBoxInsideView( view.mView, center, extent ) && IsBoxOnDrawnPages( view.mView, center, extent );
}

bool IsVirtualBoxHidden( uint64_t address, float3 center, float3 extent ) {
    return address != 0 && IsBoxHidden( LoadBufferValue<GeometryHiZFrame>( address, 0 ), center, extent );
}

/** The depth a phase tests against: the last frame's, then what this frame has drawn so far. */
uint64_t GetVirtualHiZ( VirtualCullView view, uint phase ) {
    return phase == 0 ? view.mPreviousHiZ : view.mView.mHiZFrame;
}

/** An instance as the passes here need it. */
struct VirtualInstance {
    float4x4 mTransform;
    float mScale;
    float mSway;// how far wind moves its vertices at most
    uint mFlags;
    VirtualMeshRecord mMesh;
    VirtualPart mPart;
    uint mPartIndex;// kVirtualNoIndex: the mesh's own groups
};

VirtualInstance LoadCulledInstance( GeometrySceneRecord scene, uint slot ) {
    GeometryInstanceRecord record = LoadGeometryInstanceRecord( scene, slot );
    VirtualInstance instance;
    instance.mTransform = LoadGeometryTransform( scene, slot );
    instance.mScale = record.mScale;
    instance.mSway = GetGeometrySway( scene, record );
    instance.mFlags = record.mFlags;
    instance.mMesh = LoadVirtualMesh( scene, LoadGeometryMeshRecord( scene, record.mMesh ).mVirtualMesh - 1 );
    instance.mPartIndex = kVirtualNoIndex;
    instance.mPart = LoadVirtualPart( scene, instance.mMesh, kVirtualNoIndex );
    return instance;
}

/** An instance as one of its parts sees it: spheres, boxes and errors are those of the part's block. */
VirtualInstance EnterVirtualPart( GeometrySceneRecord scene, VirtualInstance instance, uint part ) {
    if ( part == kVirtualNoIndex ) {
        return instance;
    }

    VirtualInstance entered = instance;
    entered.mPartIndex = part;
    entered.mPart = LoadVirtualPart( scene, instance.mMesh, part );
    entered.mTransform = mul( instance.mTransform, entered.mPart.GetTransform() );
    entered.mScale = instance.mScale * entered.mPart.GetScale();
    return entered;
}

VirtualNode LoadVirtualNode( GeometrySceneRecord scene, VirtualInstance instance, uint node ) {
    return LoadVirtualNode( scene, instance.mMesh, instance.mPart.mFirstNode + node );
}

uint PackVirtualNode( VirtualInstance instance, uint node ) {
    return instance.mPartIndex == kVirtualNoIndex ? node : kVirtualPartNodeBit | ( instance.mPartIndex << kVirtualPartNodeShift ) | node;
}

/** Tests a node: its children come next, or its group, unless a simpler version will do or nobody sees it. */
void VisitVirtualNode( VirtualCullFrame frame, GeometrySceneRecord scene, VirtualCullView view, VirtualInstance instance, uint owner, uint index, uint phase, uint round ) {
    VirtualNode node = LoadVirtualNode( scene, instance, index );
    if ( GetVirtualError( view, instance.mTransform, instance.mScale, node.mCenter, node.mRadius, node.mError ) <= view.mView.mLodError * kVirtualNodeMargin ) {
        return;
    }

    float3 center = mul( instance.mTransform, float4( node.mCenter, 1.0 ) ).xyz;
    float3 extent = float3( node.mRadius * instance.mScale + instance.mSway );
    if ( !IsInsideVirtualView( view, center, extent ) ) {
        return;
    }

    if ( IsVirtualBoxHidden( GetVirtualHiZ( view, phase ), center, extent ) ) {
        if ( phase == 0 && frame.mPhases > 1 ) {
            PushVirtualNode( frame, 1, 0, uint2( owner, PackVirtualNode( instance, index ) | kVirtualRetestBit ) );
        }

        return;
    }

    if ( node.mGroup == kVirtualNoIndex ) {
        if ( round < kVirtualRounds ) {
            PushVirtualNode( frame, phase, round, uint2( owner, PackVirtualNode( instance, index ) ) );
        }

        return;
    }

    // Leaves count groups as their tree does.
    uint row = instance.mPart.mFirstGroup + node.mGroup;
    WantVirtualGroup( frame, instance.mMesh.mFirstGroup + row );
    if ( LoadVirtualGroup( scene, instance.mMesh, row ).mPage != kVirtualNoIndex ) {
        PushVirtualGroup( frame, phase, uint2( owner, instance.mPart.mFirstIdentity + node.mGroup ) );
    }
}

/** Whether all of a cluster faces away: asked in the mesh's space, where its cone holds for any transform. */
bool IsVirtualClusterTurnedAway( VirtualCullView view, VirtualInstance instance, VirtualCluster cluster ) {
    int4 packed = int4( cluster.mCone << 24, cluster.mCone << 16, cluster.mCone << 8, cluster.mCone ) >> 24;
    if ( view.mSkipsTurned == 0 || instance.mSway > 0.0 || ( instance.mFlags & kGeometryDoubleSidedBit ) != 0 || packed.w >= 127 ) {
        return false;
    }

    // The inverse of an affine transform, by its cofactors.
    float3 x = float3( instance.mTransform[0][0], instance.mTransform[1][0], instance.mTransform[2][0] );
    float3 y = float3( instance.mTransform[0][1], instance.mTransform[1][1], instance.mTransform[2][1] );
    float3 z = float3( instance.mTransform[0][2], instance.mTransform[1][2], instance.mTransform[2][2] );
    float volume = dot( x, cross( y, z ) );
    if ( volume == 0.0 ) {
        return false;
    }

    bool hasPerspective = view.mEye.w != 0.0;
    float3 origin = float3( instance.mTransform[0][3], instance.mTransform[1][3], instance.mTransform[2][3] );
    float3 eye = hasPerspective ? view.mEye.xyz - origin : view.mEye.xyz;
    eye = float3( dot( cross( y, z ), eye ), dot( cross( z, x ), eye ), dot( cross( x, y ), eye ) ) / volume;

    float3 ray = hasPerspective ? cluster.mCenter - eye : eye;
    float reach = hasPerspective ? length( cluster.mExtent ) : 0.0;
    return dot( ray, float3( packed.xyz ) / 127.0 ) >= float( packed.w ) / 127.0 * length( ray ) + reach;
}

/** Whether a cluster is so small in the picture that VirtualRaster_Comp draws it. */
bool IsVirtualClusterSmall( VirtualCullFrame frame, VirtualCullView view, float3 center, float3 extent ) {
    float radius = length( extent );
    float distance = view.mEye.w != 0.0 ? length( center - view.mEye.xyz ) - radius : 1.0;
    return 2.0 * radius * view.mPixelScale < frame.mSmallSize * distance;
}

/** Tests a cluster whose level is right, and draws it, or keeps it for the second phase. */
void VisitVirtualCluster( VirtualCullFrame frame, VirtualCullView view, VirtualInstance instance, VirtualCluster cluster, uint2 entry, uint phase ) {
    float3 center = mul( instance.mTransform, float4( cluster.mCenter, 1.0 ) ).xyz;
    float3 extent = mul( abs( ( float3x3 )instance.mTransform ), cluster.mExtent ) + instance.mSway;
    if ( !IsInsideVirtualView( view, center, extent ) || IsVirtualClusterTurnedAway( view, instance, cluster ) ) {
        return;
    }

    if ( IsVirtualBoxHidden( GetVirtualHiZ( view, phase ), center, extent ) ) {
        if ( phase == 0 && frame.mPhases > 1 ) {
            KeepVirtualCluster( frame, entry );
        }

        return;
    }

    uint geometryClass = cluster.IsSolid() ? kGeometryClassOpaque : min( GetGeometryAlphaMode( instance.mFlags ), kGeometryClassMask );
    if ( geometryClass == kGeometryClassOpaque && IsVirtualClusterSmall( frame, view, center, extent ) ) {
        geometryClass = kVirtualClassSmall;
    }

    PushVirtualCluster( frame, phase, entry.x >> kVirtualViewShift, geometryClass, entry, cluster.GetTriangleCount() );
}

VirtualCullFrame LoadVirtualCullFrame( uint64_t address ) {
    return LoadBufferValue<VirtualCullFrame>( address, 0 );
}

VirtualCullView LoadVirtualCullView( VirtualCullFrame frame, uint index ) {
    return LoadBufferValue<VirtualCullView>( frame.mViews, index * sizeof( VirtualCullView ) );
}
