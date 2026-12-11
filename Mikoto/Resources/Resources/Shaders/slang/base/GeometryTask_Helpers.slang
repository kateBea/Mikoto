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

// Mesh-shader geometry. Instance culling emits one job per visible instance and 32 of its
// meshlets; a task workgroup culls those meshlets and launches one mesh workgroup per survivor:
//
//   task group g   -> job = jobs[ g ]          ( g = groupY * 65535 + groupX )
//   task lane i    -> meshlet = job.first + i, kept if inside the frustum and not occluded
//   mesh group k   -> payload.meshlets[ k ] of payload.slot
//
// Every geometry pass's push constants start with { scene, instances }: on the mesh path
// "instances" is the class's job region ( GeometryJobHeader, then the jobs ).

#pragma once

#include "Geometry_Helpers.slang"
#include "GeometryOcclusion_Helpers.slang"
#include "Memory_Helpers.slang"
#include "MeshletGeometry_Helpers.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2D<float> ) geometryTaskDepthLevels;

struct GeometryTaskPayload {
    uint mSlot;
    uint mMeshlets[kGeometryTaskMeshlets];
};

// The shared push-constant prefix of every geometry pass.
struct GeometryTaskParameters {
    uint64_t mScene;
    uint64_t mInstances;
};

MeshletDescription LoadGeometryMeshlet( GeometryInstance instance, uint meshlet ) {
    return LoadBufferValue<MeshletDescription>( instance.mMeshlets, instance.mMeshletDescriptions + meshlet * sizeof( MeshletDescription ) );
}

// Mesh-local vertex index of a meshlet-local vertex.
uint GetGeometryMeshletVertex( GeometryInstance instance, MeshletDescription meshlet, uint vertex ) {
    return LoadBufferValue<uint>( instance.mMeshlets, instance.mMeshletVertices + ( meshlet.mVertexOffset + vertex ) * sizeof( uint ) );
}

MeshletTriangle GetGeometryMeshletTriangle( GeometryInstance instance, MeshletDescription meshlet, uint triangle ) {
    return LoadBufferValue<MeshletTriangle>( instance.mMeshlets, instance.mMeshletTriangles + ( meshlet.mTriangleOffset + triangle ) * sizeof( MeshletTriangle ) );
}

// Three 8-bit meshlet-local vertex indices.
uint3 UnpackGeometryMeshletTriangle( MeshletTriangle triangle ) {
    return uint3( triangle.mVertexIndices & kMeshletIndexMask,
        ( triangle.mVertexIndices >> kMeshletIndexBits ) & kMeshletIndexMask,
        ( triangle.mVertexIndices >> ( kMeshletIndexBits * 2 ) ) & kMeshletIndexMask );
}

// World AABB of a meshlet's local box: centre M c, half extent |M_3x3| e ( Arvo ).
OcclusionBounds GetGeometryMeshletBounds( GeometryInstance instance, MeshletDescription meshlet ) {
    OcclusionBounds bounds;
    bounds.mCenter = mul( instance.mTransform, float4( meshlet.mBoundsCenter.xyz, 1 ) );
    bounds.mExtent = float4( mul( abs( ( float3x3 )instance.mTransform ), meshlet.mBoundsExtent.xyz ), 1 );
    return bounds;
}

// Frustum, then Hi-Z. Rest bounds hold only for instances whose arena positions are final.
bool IsGeometryMeshletVisible( GeometryInstance instance, MeshletDescription meshlet, GeometryJobHeader header ) {
    if ( ( instance.mFlags & kGeometryStaticBit ) == 0 || header.mCullView == 0 ) {
        return true;
    }

    GeometryCullView view = LoadBufferValue<GeometryCullView>( header.mCullView, 0 );
    OcclusionBounds bounds = GetGeometryMeshletBounds( instance, meshlet );

    if ( ( view.mFlags & kGeometryCullFrustumBit ) != 0 ) {
        for ( uint index = 0; index < 6; ++index ) {
            float4 plane = view.mPlanes[index];
            float distance = dot( plane.xyz, bounds.mCenter.xyz ) + plane.w;
            float radius = dot( abs( plane.xyz ), bounds.mExtent.xyz );
            float tolerance = 1e-5 * ( dot( abs( plane.xyz ), abs( bounds.mCenter.xyz ) ) + abs( plane.w ) + radius + 1 );

            if ( distance + radius < -tolerance ) {
                return false;
            }
        }
    }

    if ( ( header.mFlags & kGeometryJobHiZBit ) == 0 || view.mHiZFrame == 0 ) {
        return true;
    }

    GeometryHiZFrame hiZ = LoadBufferValue<GeometryHiZFrame>( view.mHiZFrame, 0 );

    if ( hiZ.mEnabled == 0 || hiZ.mLevelCount == 0 ) {
        return true;
    }

    OcclusionFrame frame;
    frame.mViewProjection = hiZ.mViewProjection;
    frame.mDimensions = hiZ.mDimensions;
    frame.mLevelCount = hiZ.mLevelCount;
    frame.mEnabled = hiZ.mEnabled;

    uint2 minimumPixel;
    uint2 maximumPixel;
    float nearestDepth;
    if ( !GetOcclusionRectangle( bounds, frame, minimumPixel, maximumPixel, nearestDepth ) ) {
        return true;
    }

    uint2 extent = maximumPixel - minimumPixel + 1;
    uint level = min( uint( ceil( log2( float( max( extent.x, extent.y ) ) ) ) ), hiZ.mLevelCount - 1 );
    uint2 first = minimumPixel >> level;
    uint2 last = maximumPixel >> level;
    uint texture = hiZ.mLevels[level];

    float depth = geometryTaskDepthLevels[NonUniformResourceIndex( texture )].Load( int3( first, 0 ) );
    depth = max( depth, geometryTaskDepthLevels[NonUniformResourceIndex( texture )].Load( int3( uint2( last.x, first.y ), 0 ) ) );
    depth = max( depth, geometryTaskDepthLevels[NonUniformResourceIndex( texture )].Load( int3( uint2( first.x, last.y ), 0 ) ) );
    depth = max( depth, geometryTaskDepthLevels[NonUniformResourceIndex( texture )].Load( int3( last, 0 ) ) );

    return nearestDepth <= depth + kHiZDepthBias;
}

// Mesh workgroup state: the instance and meshlet it draws.
struct GeometryMeshWork {
    GeometryInstance mInstance;
    MeshletDescription mMeshlet;
    uint mMeshletIndex;
};

GeometryMeshWork GetGeometryMeshWork( uint64_t scene, GeometryTaskPayload payload, uint group ) {
    GeometryMeshWork work;
    work.mInstance = LoadGeometryInstance( LoadGeometryScene( scene ), payload.mSlot );
    work.mMeshletIndex = payload.mMeshlets[group];
    work.mMeshlet = LoadGeometryMeshlet( work.mInstance, work.mMeshletIndex );
    return work;
}
