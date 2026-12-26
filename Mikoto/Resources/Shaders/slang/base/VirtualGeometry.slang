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

    // Normal and first texture coordinates always, four bytes each.
    uint GetVertexStride() {
        return 8 + ( ( mFlags & kVirtualUv1Bit ) != 0 ? 4 : 0 ) + ( ( mFlags & kVirtualColorBit ) != 0 ? 4 : 0 );
    }
};

VirtualMeshRecord LoadVirtualMesh( GeometrySceneRecord scene, uint index ) {
    return LoadBufferValue<VirtualMeshRecord>( scene.mVirtualMeshes, index * sizeof( VirtualMeshRecord ) );
}

VirtualGroup LoadVirtualGroup( GeometrySceneRecord scene, VirtualMeshRecord mesh, uint group ) {
    return LoadBufferValue<VirtualGroup>( scene.mVirtualGroups, ( mesh.mFirstGroup + group ) * sizeof( VirtualGroup ) );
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
};

VirtualClusterView LoadVirtualClusterView( GeometrySceneRecord scene, uint virtualMesh, uint group, uint cluster ) {
    VirtualClusterView view;
    view.mMesh = LoadVirtualMesh( scene, virtualMesh );
    view.mPage = GetVirtualPage( scene, LoadVirtualGroup( scene, view.mMesh, group ) );
    view.mCluster = LoadVirtualCluster( view.mPage, cluster );
    return view;
}

/** What a cluster may be off by, in the mesh's space: nothing at the finest level. */
float LoadVirtualClusterError( GeometrySceneRecord scene, VirtualClusterView view ) {
    return view.mCluster.mFinerGroup == kVirtualNoIndex ? 0.0 : LoadVirtualGroup( scene, view.mMesh, view.mCluster.mFinerGroup ).mError;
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
    return view.mMesh.mGridOrigin + float3( view.mCluster.GetOrigin() + offset ) * view.mMesh.mGridStep;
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

    return uint3( corners, corners >> 8, corners >> 16 ) & 0xFFu;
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
    uint2 first = LoadBufferValue<uint2>( view.mPage, place );
    place += 8;

    VirtualAttributes attributes;
    attributes.mNormal = UnpackVirtualNormal( first.x );
    attributes.mUv0 = view.mCluster.mUv0.xy + float2( first.y & 0xFFFFu, first.y >> 16 ) / 65535.0 * view.mCluster.mUv0.zw;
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
