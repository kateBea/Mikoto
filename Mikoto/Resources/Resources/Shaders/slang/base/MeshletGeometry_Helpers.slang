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

#ifndef MIKOTO_MESHLET_GEOMETRY_HELPERS
#define MIKOTO_MESHLET_GEOMETRY_HELPERS

// Matches the meshlet records in MeshRenderData.hh. Offsets are mesh-local;
// each draw record resolves them after the shared GPU arena has grown.
static const uint kMeshletMaxVertices = 64;
static const uint kMeshletMaxTriangles = 124;
static const uint kMeshletGroupSize = 64;
static const uint kMeshletIndexBits = 8;
static const uint kMeshletIndexMask = 255;

struct MeshletDescription {
    uint mVertexOffset;
    uint mTriangleOffset;
    uint mVertexCount;
    uint mTriangleCount;
    float4 mBoundsCenter;
    float4 mBoundsExtent;
};

// Three 8-bit meshlet-local vertex indices packed in the low 24 bits, plus the triangle's
// index in the source mesh.
struct MeshletTriangle {
    uint mVertexIndices;
    uint mOriginalTriangle;
};

#endif
