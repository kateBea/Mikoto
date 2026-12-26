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

// A shadow caster's vertex with everything its opacity may read, for alpha-tested casters and all others that aren't
// drawn from positions alone ( base/ShadowOpaque_Helpers.slang ).

#pragma once

#include "Animation_Helpers.slang"
#include "Base.slang"
#include "Memory_Helpers.slang"
#include "ShadowMap_Helpers.slang"

ShadowVertexOutput GetCoverageShadowOutput( GeometryInstance mesh, uint vertexIndex, ShadowDrawParams draw ) {
    // Opaque casters need positions and optional skinning only. Reusing the
    // per-instance alpha mode avoids another dependent material-buffer lookup.
    VertexDescription vertex;
    if ( mesh.mAlphaMode != AlphaModeOpaque ) {
        vertex = PullCoverageVertex( mesh, vertexIndex );
    } else {
        vertex = PullPositionVertex( mesh, vertexIndex );
    }

    float4 worldPosition = ApplySkinningPosition( vertex, mesh );
    uint recordOffset = draw.mRecord * sizeof( ShadowRecord );

    float4x4 viewProjection = LoadBufferValue<float4x4>( draw.mRecords, recordOffset + draw.mFace * sizeof( float4x4 ) );
    ShadowMetadata metadata = LoadBufferValue<ShadowMetadata>( draw.mRecords, recordOffset + ShadowMetadataOffset );

    ShadowVertexOutput o;

    o.mPosition = mul( viewProjection, worldPosition );
    o.mMaterialIndex = mesh.mMaterialIndex;
    o.mAlphaMode = mesh.mAlphaMode;
    o.mFaceFlags = mesh.mFaceFlags;
    o.mDrawIdentity = mesh.mSlot + 1;
    o.mUv0 = vertex.mUv0;
    o.mUv1 = vertex.mUv1;
    o.mVertexAlpha = vertex.mColor.a;
    o.mGraphColor = vertex.mColor;
    o.mGraphNormal = ( mesh.mFaceFlags & MaterialGraphCoverageAttributesBit ) != 0 ?
        ApplySkinning( vertex, mesh ).mNormal : float3( 0, 1, 0 );
    o.mWorldPosition = worldPosition.xyz;
    o.mLightPositionRange = metadata.mPositionRange;
    o.mLightType = metadata.mLightType;

    return o;
}
