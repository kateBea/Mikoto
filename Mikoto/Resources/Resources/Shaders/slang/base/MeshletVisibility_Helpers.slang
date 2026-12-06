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

#ifndef MIKOTO_MESHLET_VISIBILITY_HELPERS
#define MIKOTO_MESHLET_VISIBILITY_HELPERS

#include "Animation_Helpers.slang"
#include "GeometryOcclusion_Helpers.slang"
#include "MeshletGeometry_Helpers.slang"

MKT_DECLARE_TEXTURE_SRV( Texture2D<float> ) meshletDepthLevels;

struct MeshletCullFrame {
    float4 mPlanes[6];
    Pointer mOcclusionFrame;
    uint mFrustumEnabled;
    uint mPadding;
};

bool CanCullMeshlet( MeshGeometryInfo mesh ) {
    // Rest bounds cannot bound arbitrary GPU skinning, IK or wind. CPU-deformed
    // bounds are uploaded with the same position revision as both meshlet streams.
    return mesh.mHasArmature == 0 && mesh.mSkinningMatricesID <= 0 && mesh.mSkinnedPositions == 0 && !any( mesh.mFoliageMotion.yzw != 0 );
}

OcclusionBounds GetMeshletBounds( MeshGeometryInfo mesh, MeshletDescription meshlet ) {
    OcclusionBounds bounds;
    bounds.mCenter = mul( mesh.mTransform, float4( meshlet.mBoundsCenter.xyz, 1 ) );
    bounds.mExtent = float4( mul( abs( (float3x3)mesh.mTransform ), meshlet.mBoundsExtent.xyz ), 1 );
    return bounds;
}

bool IsMeshletInsidePlane( OcclusionBounds bounds, float4 plane ) {
    float distance = dot( plane.xyz, bounds.mCenter.xyz ) + plane.w;
    float radius = dot( abs( plane.xyz ), bounds.mExtent.xyz );
    float tolerance = 1e-5 * ( dot( abs( plane.xyz ), abs( bounds.mCenter.xyz ) ) + abs( plane.w ) + radius + 1 );
    return distance + radius >= -tolerance;
}

bool IsMeshletOccluded( OcclusionBounds bounds, OcclusionFrame frame ) {
    uint2 minimumPixel;
    uint2 maximumPixel;
    float nearestDepth;
    if ( !GetOcclusionRectangle( bounds, frame, minimumPixel, maximumPixel, nearestDepth ) ) {
        return false;
    }
    uint2 extent = maximumPixel - minimumPixel + 1;
    uint level = min( uint( ceil( log2( float( max( extent.x, extent.y ) ) ) ) ), frame.mLevelCount - 1 );
    uint2 first = minimumPixel >> level;
    uint2 last = maximumPixel >> level;
    uint texture = frame.mLevels[level];
    float depth = meshletDepthLevels[NonUniformResourceIndex( texture )].Load( int3( first, 0 ) );
    depth = max( depth, meshletDepthLevels[NonUniformResourceIndex( texture )].Load( int3( uint2( last.x, first.y ), 0 ) ) );
    depth = max( depth, meshletDepthLevels[NonUniformResourceIndex( texture )].Load( int3( uint2( first.x, last.y ), 0 ) ) );
    depth = max( depth, meshletDepthLevels[NonUniformResourceIndex( texture )].Load( int3( last, 0 ) ) );
    return nearestDepth > depth + kHiZDepthBias;
}

bool IsMeshletVisible( MeshGeometryInfo mesh, MeshletDescription meshlet, MeshletCullFrame frame ) {
    if ( !CanCullMeshlet( mesh ) ) {
        return true;
    }
    OcclusionBounds bounds = GetMeshletBounds( mesh, meshlet );
    if ( frame.mFrustumEnabled != 0 ) {
        for ( uint index = 0; index < 6; ++index ) {
            if ( !IsMeshletInsidePlane( bounds, frame.mPlanes[index] ) ) {
                return false;
            }
        }
    }
    if ( frame.mOcclusionFrame != 0 ) {
        OcclusionFrame occlusion = LoadBufferValue<OcclusionFrame>( frame.mOcclusionFrame, 0 );
        if ( occlusion.mEnabled != 0 && occlusion.mLevelCount != 0 && IsMeshletOccluded( bounds, occlusion ) ) {
            return false;
        }
    }
    return true;
}

#endif
