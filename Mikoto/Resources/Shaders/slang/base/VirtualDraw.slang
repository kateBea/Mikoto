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

// What the mesh shaders that draw clusters share: a mesh group for each entry of a list ( base/VirtualCulling.slang ).

#pragma once

#include "Geometry_Helpers.slang"

static const uint kVirtualDrawRow = 256;
static const uint kVirtualDrawThreads = 64;
static const uint kVirtualDrawSlotMask = ( 1u << 20 ) - 1;

/**
 * The entry of a mesh group: { slot, identity of the cluster's first triangle }. False past the list's end, with the
 * list's first entry, so that a group without a cluster of its own still reads one: groups only run over lists that
 * have entries.
 */
bool LoadVirtualDraw( uint64_t clusters, uint64_t head, uint capacity, uint3 group, out uint2 entry ) {
    uint index = group.y * kVirtualDrawRow + group.x;
    bool isListed = index < min( LoadBufferValue<uint>( head, 12 ), capacity );
    entry = LoadBufferValue<uint2>( clusters, ( isListed ? index : 0 ) * sizeof( uint2 ) );
    return isListed;
}

GeometryInstance LoadVirtualDrawInstance( GeometrySceneRecord scene, uint2 entry ) {
    return LoadVirtualInstance( scene, entry.x & kVirtualDrawSlotMask, GetVirtualTriangleGroup( entry.y ), GetVirtualTriangleCluster( entry.y ) );
}

/**
 * The { vertices, triangles } a mesh group puts out: none if its cluster isn't drawn. D3D12 refuses a mesh shader with
 * two calls of SetMeshOutputCounts, and its compiler makes two of one that a branch follows or leads to. So every group
 * loads its cluster, and only these numbers say whether it is drawn.
 */
uint2 GetVirtualDrawCounts( GeometryInstance instance, bool isDrawn ) {
    return uint2( instance.mVirtual.mCluster.GetVertexCount(), instance.mVirtual.mCluster.GetTriangleCount() ) * uint( isDrawn );
}
