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

// Vertices of casters that are drawn into the pages of the sun's virtual shadow map.

#pragma once

#include "ShadowCoverage_Helpers.slang"
#include "ShadowOpaque_Helpers.slang"
#include "ShadowPagesDraw.slang"

// The clip distances come last: pixel shaders leave them out. One vector, because each entry of an array takes a
// register of its own, and D3D12 has two for them.
struct ShadowPagesVertex {
    ShadowOpaqueDirectionalOutput mVertex;
    float mClip0 : SV_ClipDistance0;
    float mClip1 : SV_ClipDistance1;
    float mClip2 : SV_ClipDistance2;
    float mClip3 : SV_ClipDistance3;
};

struct ShadowPagesCoverageVertex {
    ShadowVertexOutput mVertex;
    float mClip0 : SV_ClipDistance0;
    float mClip1 : SV_ClipDistance1;
    float mClip2 : SV_ClipDistance2;
    float mClip3 : SV_ClipDistance3;
};

ShadowPagesVertex GetShadowPagesVertex( ShadowOpaqueDirectionalOutput vertex, ShadowDrawParams draw ) {
    ShadowPagesVertex output;
    output.mVertex = vertex;
    float4 clip = GetShadowPagesClip( draw.mPages, draw.mLevel, vertex.mPosition );
    output.mClip0 = clip.x;
    output.mClip1 = clip.y;
    output.mClip2 = clip.z;
    output.mClip3 = clip.w;
    return output;
}

ShadowPagesCoverageVertex GetShadowPagesCoverageVertex( ShadowVertexOutput vertex, ShadowDrawParams draw ) {
    ShadowPagesCoverageVertex output;
    output.mVertex = vertex;
    float4 clip = GetShadowPagesClip( draw.mPages, draw.mLevel, vertex.mPosition );
    output.mClip0 = clip.x;
    output.mClip1 = clip.y;
    output.mClip2 = clip.z;
    output.mClip3 = clip.w;
    return output;
}
