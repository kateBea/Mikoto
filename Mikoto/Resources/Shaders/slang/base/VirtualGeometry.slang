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

// Virtual geometry: a mesh as clusters of up to 128 triangles at every level of detail ( Core/VirtualGeometryTypes.hh ).
//
//   mesh record -> groups -> page ( where it is in memory ) -> clusters -> vertices, triangles
//
// A cluster is drawn where its group's simpler version would be too coarse and the cluster itself isn't:
//
//   error( its group ) > limit  and  error( the group it was made from ) <= limit
//
// The second also counts as true while that finer group isn't in memory. Errors never shrink toward simpler levels, so
// exactly one level is drawn everywhere, without the clusters knowing of each other.
// Karis and others, "Nanite: A Deep Dive", 2021.
// https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf
//
// A mesh may be made of parts: blocks, such as the branch of a tree, that stand in it many times but are stored once. What
// identities call a group is its place among those of all parts, and behind them the mesh's own; a part says which row of
// the table that is, and how its block's space lies in the mesh's.

#pragma once

#include "BufferReference.slang"
#include "Geometry_Types.slang"

static const uint kVirtualTriangleBits = 7;
static const uint kVirtualClusterBits = 5;
static const uint kVirtualMaxTriangles = 1u << kVirtualTriangleBits;
static const uint kVirtualMaxVertices = 128;
static const uint kVirtualMaxClusters = 1u << kVirtualClusterBits;
static const uint kVirtualNodeWidth = 16;
static const uint kVirtualPageAlignment = 16;
static const uint kVirtualNoIndex = 0xFFFFFFFFu;

// VirtualMeshRecord::mFlags
static const uint kVirtualUv1Bit = 1u << 0;
static const uint kVirtualColorBit = 1u << 1;
static const uint kVirtualUv0Bit = 1u << 2;

// In a visibility identity's triangle: it names a cluster's, not one of the mesh's index buffer.
static const uint kVirtualTriangleFlag = 1u << 31;

struct VirtualGroup {
    float3 mCenter;
    float mRadius;
    float mError;
    uint mClusterCount;
    uint mPage;// in units of kVirtualPageAlignment; kVirtualNoIndex: not in memory
    uint mLevel;
};

struct VirtualNode {
    float3 mCenter;
    float mRadius;
    float mError;
    uint mFirstChild;
    uint mChildCount;
    uint mGroup;// a leaf's

    // It leads to the trees of a part's block, not to a group or nodes: mFirstChild names the part.
    bool IsPart() {
        return mGroup == kVirtualNoIndex && mChildCount == 0;
    }
};

struct VirtualPart {
    float4 mRows[3];// from the block's space to the mesh's
    uint mFirstIdentity;
    uint mFirstGroup;
    uint mFirstNode;
    uint mRootCount;

    /** The row of a group in the mesh's table. */
    uint GetRow( uint identity ) {
        return mFirstGroup + identity - mFirstIdentity;
    }

    float4x4 GetTransform() {
        return float4x4( mRows[0], mRows[1], mRows[2], float4( 0.0, 0.0, 0.0, 1.0 ) );
    }

    float GetScale() {
        float3 squares = mRows[0].xyz * mRows[0].xyz + mRows[1].xyz * mRows[1].xyz + mRows[2].xyz * mRows[2].xyz;
        return sqrt( max( squares.x, max( squares.y, squares.z ) ) );
    }

    bool IsMirrored() {
        return dot( mRows[0].xyz, cross( mRows[1].xyz, mRows[2].xyz ) ) < 0.0;
    }
};

struct VirtualCluster {
    float3 mCenter;
    uint mFinerGroup;
    float3 mExtent;
    uint mCone;
    uint2 mOrigin;
    uint mLayout;
    uint mVertices;
    float4 mUv0;
    float4 mUv1;

    uint GetVertexCount() {
        return mLayout & 0xFFu;
    }

    uint GetTriangleCount() {
        return ( mLayout >> 8 ) & 0xFFu;
    }

    uint3 GetPositionBits() {
        return ( uint3( mLayout ) >> uint3( 16, 21, 26 ) ) & 31u;
    }

    // Its triangles leave out already what the material cuts away.
    bool IsSolid() {
        return ( mLayout >> 31 ) != 0;
    }

    // Three numbers of 21 bits.
    uint3 GetOrigin() {
        const uint mask = ( 1u << 21 ) - 1;
        return uint3( mOrigin.x & mask, ( ( mOrigin.x >> 21 ) | ( mOrigin.y << 11 ) ) & mask, ( mOrigin.y >> 10 ) & mask );
    }
};

struct VirtualMeshRecord {
    float3 mGridOrigin;
    float mGridStep;
    uint mFirstNode;
    uint mRootCount;
    uint mFirstGroup;
    uint mFlags;
    uint mFirstPart;
    uint mFirstOwner;    // in rows of the table of parts
    uint mPartIdentities;// identities of groups from here on are the mesh's own
    uint mBlockGroups;   // rows before the mesh's own groups

    // Normal and first texture coordinates always, four bytes each.
    uint GetVertexStride() {
        return 4 + ( ( mFlags & kVirtualUv0Bit ) != 0 ? 4 : 0 ) + ( ( mFlags & kVirtualUv1Bit ) != 0 ? 4 : 0 ) + ( ( mFlags & kVirtualColorBit ) != 0 ? 4 : 0 );
    }
};

VirtualMeshRecord LoadVirtualMesh( GeometrySceneRecord scene, uint index ) {
    return LoadBufferValue<VirtualMeshRecord>( scene.mVirtualMeshes, index * sizeof( VirtualMeshRecord ) );
}

/** Which part a group belongs to; kVirtualNoIndex for the mesh's own. */
uint FindVirtualPart( GeometrySceneRecord scene, VirtualMeshRecord mesh, uint identity ) {
    if ( identity >= mesh.mPartIdentities ) {
        return kVirtualNoIndex;
    }

    return LoadBufferValue<uint>( scene.mVirtualParts, mesh.mFirstOwner * sizeof( VirtualPart ) + identity * sizeof( uint ) );
}

/** A part, or the mesh itself, which is like a part that stands at its origin. */
VirtualPart LoadVirtualPart( GeometrySceneRecord scene, VirtualMeshRecord mesh, uint part ) {
    if ( part != kVirtualNoIndex ) {
        return LoadBufferValue<VirtualPart>( scene.mVirtualParts, ( mesh.mFirstPart + part ) * sizeof( VirtualPart ) );
    }

    VirtualPart own;
    own.mRows[0] = float4( 1.0, 0.0, 0.0, 0.0 );
    own.mRows[1] = float4( 0.0, 1.0, 0.0, 0.0 );
    own.mRows[2] = float4( 0.0, 0.0, 1.0, 0.0 );
    own.mFirstIdentity = mesh.mPartIdentities;
    own.mFirstGroup = mesh.mBlockGroups;
    own.mFirstNode = 0;
    own.mRootCount = mesh.mRootCount;
    return own;
}

/** @param row In the mesh's table ( VirtualPart::GetRow ). */
VirtualGroup LoadVirtualGroup( GeometrySceneRecord scene, VirtualMeshRecord mesh, uint row ) {
    return LoadBufferValue<VirtualGroup>( scene.mVirtualGroups, ( mesh.mFirstGroup + row ) * sizeof( VirtualGroup ) );
}

/** The identity of the group that a cluster was made from: blocks count from their own first one. */
uint GetVirtualFinerGroup( VirtualCluster cluster, VirtualPart part, uint partIndex ) {
    return partIndex == kVirtualNoIndex ? cluster.mFinerGroup : part.mFirstIdentity + cluster.mFinerGroup;
}

VirtualNode LoadVirtualNode( GeometrySceneRecord scene, VirtualMeshRecord mesh, uint node ) {
    return LoadBufferValue<VirtualNode>( scene.mVirtualNodes, ( mesh.mFirstNode + node ) * sizeof( VirtualNode ) );
}

uint64_t GetVirtualPage( GeometrySceneRecord scene, VirtualGroup group ) {
    return scene.mVirtualPages + uint64_t( group.mPage ) * kVirtualPageAlignment;
}

VirtualCluster LoadVirtualCluster( uint64_t page, uint cluster ) {
    return LoadBufferValue<VirtualCluster>( page, cluster * sizeof( VirtualCluster ) );
}

/** The identity of a cluster's first triangle; the others count up from it. */
uint PackVirtualTriangle( uint group, uint cluster ) {
    return kVirtualTriangleFlag | ( ( ( group << kVirtualClusterBits ) | cluster ) << kVirtualTriangleBits );
}

bool IsVirtualTriangle( uint identity ) {
    return ( identity & kVirtualTriangleFlag ) != 0;
}

uint GetVirtualTriangleGroup( uint identity ) {
    return ( identity & ~kVirtualTriangleFlag ) >> ( kVirtualTriangleBits + kVirtualClusterBits );
}

uint GetVirtualTriangleCluster( uint identity ) {
    return ( identity >> kVirtualTriangleBits ) & ( kVirtualMaxClusters - 1 );
}

/** A cluster and all it takes to read its vertices. */
struct VirtualClusterView {
    uint64_t mPage;// 0: none
    VirtualCluster mCluster;
    VirtualMeshRecord mMesh;
    VirtualPart mPart;
    uint mPartIndex;// kVirtualNoIndex: the mesh's own
};

VirtualClusterView LoadVirtualClusterView( GeometrySceneRecord scene, uint virtualMesh, uint group, uint cluster ) {
    VirtualClusterView view;
    view.mMesh = LoadVirtualMesh( scene, virtualMesh );
    view.mPartIndex = FindVirtualPart( scene, view.mMesh, group );
    view.mPart = LoadVirtualPart( scene, view.mMesh, view.mPartIndex );
    view.mPage = GetVirtualPage( scene, LoadVirtualGroup( scene, view.mMesh, view.mPart.GetRow( group ) ) );
    view.mCluster = LoadVirtualCluster( view.mPage, cluster );
    return view;
}

/** What a cluster may be off by, in the mesh's space: nothing at the finest level. */
float LoadVirtualClusterError( GeometrySceneRecord scene, VirtualClusterView view ) {
    if ( view.mCluster.mFinerGroup == kVirtualNoIndex ) {
        return 0.0;
    }

    uint finer = GetVirtualFinerGroup( view.mCluster, view.mPart, view.mPartIndex );
    VirtualPart part = view.mPart;
    if ( finer < view.mMesh.mPartIdentities && view.mPartIndex == kVirtualNoIndex ) {
        part = LoadVirtualPart( scene, view.mMesh, FindVirtualPart( scene, view.mMesh, finer ) );
    }

    return LoadVirtualGroup( scene, view.mMesh, part.GetRow( finer ) ).mError * part.GetScale();
}

float3 LoadVirtualPosition( VirtualClusterView view, uint vertex ) {
    uint3 bits = view.mCluster.GetPositionBits();
    uint stride = bits.x + bits.y + bits.z;
    uint first = vertex * stride;
    uint3 words = LoadBufferValue<uint3>( view.mPage, view.mCluster.mVertices + view.mCluster.GetVertexCount() * view.mMesh.GetVertexStride() + ( first / 32 ) * 4 );

    // Up to 63 bits that start anywhere in the first word.
    uint shift = first % 32;
    uint64_t number = ( uint64_t( words.x ) | ( uint64_t( words.y ) << 32 ) ) >> shift;
    if ( shift != 0 ) {
        number |= uint64_t( words.z ) << ( 64 - shift );
    }

    uint3 offset = uint3( uint( number ), uint( number >> bits.x ), uint( number >> ( bits.x + bits.y ) ) ) & ( ( uint3( 1 ) << bits ) - 1 );
    float3 position = view.mMesh.mGridOrigin + float3( view.mCluster.GetOrigin() + offset ) * view.mMesh.mGridStep;
    return view.mPartIndex == kVirtualNoIndex ? position : mul( view.mPart.GetTransform(), float4( position, 1.0 ) ).xyz;
}

// Three bytes that need not start at a word.
uint3 LoadVirtualTriangle( VirtualClusterView view, uint triangle ) {
    uint3 bits = view.mCluster.GetPositionBits();
    uint vertexCount = view.mCluster.GetVertexCount();
    uint positions = ( vertexCount * ( bits.x + bits.y + bits.z ) + 31 ) / 32 * 4;
    uint place = view.mCluster.mVertices + vertexCount * view.mMesh.GetVertexStride() + positions + triangle * 3;
    uint2 words = LoadBufferValue<uint2>( view.mPage, place & ~3u );
    uint shift = ( place & 3u ) * 8;
    uint corners = words.x >> shift;
    if ( shift != 0 ) {
        corners |= words.y << ( 32 - shift );
    }

    uint3 found = uint3( corners, corners >> 8, corners >> 16 ) & 0xFFu;
    return view.mPartIndex != kVirtualNoIndex && view.mPart.IsMirrored() ? found.xzy : found;
}

// Out of the octahedron: Meyer and others, "On Floating-Point Normal Vectors", 2010.
float3 UnpackVirtualNormal( uint packed ) {
    float2 flat = float2( packed & 0xFFFFu, packed >> 16 ) / 65535.0 * 2.0 - 1.0;
    float3 normal = float3( flat, 1.0 - abs( flat.x ) - abs( flat.y ) );
    if ( normal.z < 0.0 ) {
        normal.xy = ( 1.0 - abs( normal.yx ) ) * select( normal.xy >= 0.0, float2( 1.0 ), float2( -1.0 ) );
    }

    return normalize( normal );
}

struct VirtualAttributes {
    float3 mNormal;
    float2 mUv0;
    float2 mUv1;
    float4 mColor;
};

VirtualAttributes LoadVirtualAttributes( VirtualClusterView view, uint vertex ) {
    uint place = view.mCluster.mVertices + vertex * view.mMesh.GetVertexStride();
    uint normal = LoadBufferValue<uint>( view.mPage, place );
    place += 4;

    VirtualAttributes attributes;
    attributes.mNormal = UnpackVirtualNormal( normal );
    if ( view.mPartIndex != kVirtualNoIndex ) {
        // The inverse transpose, but for its length.
        float3 x = view.mPart.mRows[0].xyz;
        float3 y = view.mPart.mRows[1].xyz;
        float3 z = view.mPart.mRows[2].xyz;
        float3 turned = float3( dot( cross( y, z ), attributes.mNormal ), dot( cross( z, x ), attributes.mNormal ), dot( cross( x, y ), attributes.mNormal ) );
        attributes.mNormal = normalize( view.mPart.IsMirrored() ? -turned : turned );
    }

    attributes.mUv0 = float2( 0.0 );

    if ( ( view.mMesh.mFlags & kVirtualUv0Bit ) != 0 ) {
        uint packed = LoadBufferValue<uint>( view.mPage, place );
        attributes.mUv0 = view.mCluster.mUv0.xy + float2( packed & 0xFFFFu, packed >> 16 ) / 65535.0 * view.mCluster.mUv0.zw;
        place += 4;
    }

    attributes.mUv1 = attributes.mUv0;
    attributes.mColor = float4( 1.0 );

    if ( ( view.mMesh.mFlags & kVirtualUv1Bit ) != 0 ) {
        uint packed = LoadBufferValue<uint>( view.mPage, place );
        attributes.mUv1 = view.mCluster.mUv1.xy + float2( packed & 0xFFFFu, packed >> 16 ) / 65535.0 * view.mCluster.mUv1.zw;
        place += 4;
    }

    if ( ( view.mMesh.mFlags & kVirtualColorBit ) != 0 ) {
        uint packed = LoadBufferValue<uint>( view.mPage, place );
        attributes.mColor = float4( uint4( packed, packed >> 8, packed >> 16, packed >> 24 ) & 0xFFu ) / 255.0;
    }

    return attributes;
}
