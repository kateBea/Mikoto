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

// Expand a material silhouette along its projected normal to form a contour shell. The
// expansion uses viewport scaling so outline width follows screen-space settings.


#include "base/Animation_Helpers.slang"
#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Material_Helpers.slang"
#include "base/Memory_Helpers.slang"

struct DrawParams {
    Pointer mMeshDrawPtr;
    Pointer mSkinningPtr;
    Pointer mAttributes;
    Pointer mCameraPtr;

    Pointer mMaterialsPtr;

    Pointer mClusterPtr;
    Pointer mLightsPtr;

    float2 mGridSize1;
    float mGridSizeZ;
    uint mRayIndirect;

    uint mClusterBufferSize;
    uint mLightsBufferSize;

    uint mEnableSsao;

    uint mBrdfColorTargetID;
    uint mPrefilterCubeRtID;
    uint mIrradianceCubeRtID;

    uint mSamplerCubeID;
    uint mSamplerBasicID;

    uint mActiveLightCount;

    uint mPrefilterMipLevelsAndSkybox;
    float mScaleIblAmbient;

    uint mRayDirect;

    uint mShadowInfoBufferID;
    uint mShadowRecordCount;
};

MKT_DECLARE_STRUCTURED_SRV buffers;
MKT_DECLARE_PUSH_CONSTANT( DrawParams, parameters );


struct GeometryVertexOutput {
    float3 mFragmentViewPos : TEXCOORD0;
    float3 mFragmentWorldPos : TEXCOORD1;
    float3 mNormal : NORMAL;
    float2 mTexCoord0 : TEXCOORD3;
    float2 mTexCoord1 : TEXCOORD4;
    float4 mColor : TEXCOORD5;

    nointerpolation uint mMaterialIndex : TEXCOORD6;
    nointerpolation uint mFaceFlags : TEXCOORD7;
    nointerpolation uint mDrawIdentity : TEXCOORD8;

    float4 mPositionH : SV_Position;
};


GeometryVertexOutput GetGeometryVertex( uint vertexIndex, uint instanceIndex, Pointer geometry ) {
    GeometryVertexOutput o;

    MeshGeometryInfo meshInfo = LoadMeshGeometry( geometry, instanceIndex );

    // The workgroup remaps to the original mesh-local vertex streams.
    VertexDescription vertex = PullShadingVertex( meshInfo, parameters.mAttributes, vertexIndex );

    SkinningResult skinningResult = ApplySkinning( vertex, meshInfo, parameters.mSkinningPtr );

    float4 worldPos = skinningResult.mPosition;
    float3 worldNormal = skinningResult.mNormal;

    // Reuse the camera value for all projections in this invocation. Repeated
    // reference indexing can emit duplicate matrix loads before driver optimization.
    const CameraInfo camera = LoadBufferValue<CameraInfo>( parameters.mCameraPtr, 0 );

    o.mTexCoord0 = vertex.mUv0;
    o.mTexCoord1 = vertex.mUv1;
    o.mColor = vertex.mColor;

    o.mFragmentWorldPos = worldPos.xyz;
    o.mFragmentViewPos = mul( camera.mViewMatrix, worldPos ).xyz;
    o.mNormal = worldNormal;

    o.mDrawIdentity = instanceIndex + 1;
    o.mMaterialIndex = meshInfo.mMaterialIndex;
    o.mFaceFlags = meshInfo.mFaceFlags;

    o.mPositionH = CameraClipPosition( worldPos, camera );

    MaterialParameters material = ( ( BufferReference<MaterialParameters> )parameters.mMaterialsPtr )[meshInfo.mMaterialIndex];
    float4 projectedNormal = mul( camera.mProjection, mul( camera.mViewMatrix, float4( worldNormal, 0 ) ) );

    // Differentiate the perspective divide, then normalize in pixel space.
    float2 direction = ( projectedNormal.xy * o.mPositionH.w - o.mPositionH.xy * projectedNormal.w ) * camera.mScreenDimensions.xy;
    float lengthSquared = dot( direction, direction );
    if ( lengthSquared > 1e-12 && o.mPositionH.w > 0 ) {
        o.mPositionH.xy += direction * rsqrt( lengthSquared ) * ( 2 * material.mSubsurfaceColorOpacity.a / camera.mScreenDimensions.xy ) * o.mPositionH.w;
    }

    return o;
}

#include "base/GeometryMesh_Helpers.slang"

// Local vertex remaps and packed micro-indices follow Foundation's mesh shader;
// Mikoto keeps its material, camera, skinning, wind and shadow-view calculations.
// https://github.com/lukasino1214/foundation/blob/e59485fd8d89beca76d2677655171bd366d5912e/src/graphics/virtual_geometry/tasks/draw_meshlets.slang
[shader( "mesh" )]
[outputtopology( "triangle" )]
[numthreads( kMeshletGroupSize, 1, 1 )]
void main( uint thread : SV_GroupIndex, uint3 group : SV_GroupID,
    OutputVertices<GeometryVertexOutput, kMeshletMaxVertices> vertices,
    OutputIndices<uint3, kMeshletMaxTriangles> triangles ) {
    
    // This push slot points to a draw record for mesh pipelines, and to the
    // geometry array for indexed pipelines. Pixel shaders do not read this slot.
    GeometryMeshDrawRecord record = LoadBufferValue<GeometryMeshDrawRecord>( parameters.mMeshDrawPtr, 0 );

    // Expanded contour shells must retain candidates outside unexpanded bounds.
    record.mCullingMode = 0;
    GeometryMeshWork work = GetGeometryMeshWork( record, group.x );
    SetMeshOutputCounts( work.mMeshlet.mVertexCount, work.mMeshlet.mTriangleCount );

    if ( thread < work.mMeshlet.mVertexCount ) {
        uint vertex = GetGeometryMeshVertexIndex( record, work, thread );
        vertices[thread] = GetGeometryVertex( vertex, work.mInstance, record.mGeometry );
    }

    for ( uint triangle = thread; triangle < work.mMeshlet.mTriangleCount; triangle += kMeshletGroupSize ) {
        triangles[triangle] = GetGeometryMeshTriangle( record, work, triangle );
    }
}
