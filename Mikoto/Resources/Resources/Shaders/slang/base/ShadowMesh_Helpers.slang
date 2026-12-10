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

#ifndef MIKOTO_SHADOW_MESH_HELPERS
#define MIKOTO_SHADOW_MESH_HELPERS

#include "Animation_Helpers.slang"
#include "GeometryMesh_Helpers.slang"
#include "ShadowMap_Helpers.slang"

static const uint kShadowIndexedPositionBit = 1u << 0;

bool IsPositionOnlyShadow( MeshGeometryInfo mesh ) {
    // Match AppendViewDraws: cached poses have a dedicated position stream;
    // rigid opaque casters exclude armatures and vertex-dependent foliage.
    return mesh.mAlphaMode == PBR_ALPHA_OPAQUE && ( mesh.mSkinnedPositions != 0 ||
        ( mesh.mSkinningMatricesID <= 0 && mesh.mHasArmature == 0 &&
          all( mesh.mFoliageMotion.yzw == 0 ) ) );
}

bool IsShadowBoundsVisible( OcclusionBounds bounds, float4x4 viewProjection ) {
    // Clip depth is [0,1]. These are the light's planes, never camera Hi-Z.
    return IsMeshletInsidePlane( bounds, viewProjection[3] + viewProjection[0] ) &&
        IsMeshletInsidePlane( bounds, viewProjection[3] - viewProjection[0] ) &&
        IsMeshletInsidePlane( bounds, viewProjection[3] + viewProjection[1] ) &&
        IsMeshletInsidePlane( bounds, viewProjection[3] - viewProjection[1] ) &&
        IsMeshletInsidePlane( bounds, viewProjection[2] ) &&
        IsMeshletInsidePlane( bounds, viewProjection[3] - viewProjection[2] );
}

bool IsShadowCasterVisible( GeometryMeshDrawRecord record, GeometryMeshWork work, float4x4 viewProjection ) {
    if ( work.mDraw.mInstanceCount == 0 ) {
        return false;
    }
    if ( ( record.mFlags & kGeometryMeshLightCullBit ) == 0 || record.mCullFrame == 0 ) {
        return true;
    }
    // Light records use this slot for GeometryCullModule's conservative draw
    // bounds. Reject whole casters before fetching meshlet/vertex/instance data.
    // Merged commands carry union bounds; animated bounds are marked unknown.
    OcclusionBounds bounds = LoadBufferValue<OcclusionBounds>( record.mCullFrame, work.mDrawIndex * sizeof( OcclusionBounds ) );
    return bounds.mExtent.w == 0 || IsShadowBoundsVisible( bounds, viewProjection );
}

bool IsShadowMeshletVisible( GeometryMeshDrawRecord record, GeometryMeshWork work,
    MeshGeometryInfo mesh, float4x4 viewProjection ) {
    if ( ( record.mFlags & kGeometryMeshLightCullBit ) == 0 || record.mTriangleStride == 0 ) {
        return true;
    }
    // Bind-pose boxes cannot contain arbitrary skinning/IK. Retain those jobs.
    if ( mesh.mHasArmature != 0 || mesh.mSkinningMatricesID > 0 || mesh.mSkinnedPositions != 0 ) {
        return true;
    }
    OcclusionBounds bounds = GetMeshletBounds( mesh, work.mMeshlet );
    // Match GeometryCullModule::UpdateInstance: the full wind envelope bounds
    // trunk bend (including its downward arc), branch motion and leaf flutter.
    // A time-independent envelope avoids culling popping as the wind changes.
    float scale = max( length( mul( mesh.mTransform, float4( 1, 0, 0, 0 ) ).xyz ),
        max( length( mul( mesh.mTransform, float4( 0, 1, 0, 0 ) ).xyz ),
            length( mul( mesh.mTransform, float4( 0, 0, 1, 0 ) ).xyz ) ) );
    float motion = ( mesh.mFoliageMotion.x * mesh.mFoliageMotion.y * 2 +
        mesh.mFoliageMotion.z * 2 + mesh.mFoliageMotion.w * 2 ) * scale;
    bounds.mExtent.xyz += motion;
    return IsShadowBoundsVisible( bounds, viewProjection );
}

ShadowVertexOutput GetShadowVertex( uint vertexIndex, MeshGeometryInfo mesh,
    float4x4 viewProjection, ShadowMetadata light, ShadowDrawParams draw ) {
    // The parent mesh group supplies invariant mesh/light data once. Only the
    // mesh-local vertex attributes and optional skinning vary between lanes.
    VertexDescription vertex = ( VertexDescription )0;
    if ( mesh.mAlphaMode != PBR_ALPHA_OPAQUE ) {
        vertex = PullCoverageVertex( mesh, draw.mAttributes, vertexIndex );
    }
    else {
        vertex = PullPositionVertex( mesh, draw.mAttributes, vertexIndex );
    }
    float4 world = ApplySkinningPosition( vertex, mesh, draw.mSkinning );
    ShadowVertexOutput output;
    output.mPosition = mul( viewProjection, world );
    output.mMaterialIndex = mesh.mMaterialIndex;
    output.mAlphaMode = mesh.mAlphaMode;
    output.mFaceFlags = mesh.mFaceFlags;
    output.mUv0 = vertex.mUv0;
    output.mUv1 = vertex.mUv1;
    output.mVertexAlpha = vertex.mColor.a;
    output.mGraphColor = vertex.mColor;
    output.mGraphNormal = ( mesh.mFaceFlags & MaterialGraphCoverageAttributesBit ) != 0 ?
        ApplySkinning( vertex, mesh, draw.mSkinning ).mNormal : float3( 0, 1, 0 );
    output.mWorldPosition = world.xyz;
    output.mLightPositionRange = light.mPositionRange;
    output.mLightType = light.mLightType;
    return output;
}

#endif
