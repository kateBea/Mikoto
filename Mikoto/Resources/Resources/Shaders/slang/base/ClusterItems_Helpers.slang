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

// Per-cluster item lists beside the light lists. The view-space cluster grid ( ClusterHeader's
// bounds, LightCullingAABBGen_Comp ) is shared; each other kind of item that pixels look up by
// cluster ( decals now, reflection probes later ) keeps its own buffer of fixed-size lists:
//
//   list( c ) = [ count, index 0, index 1, ..., index ( capacity - 1 ) ]   at c * ( 1 + capacity ) words
//
// Indices are written in ascending order, so a kind whose items are sorted on the CPU ( decals by
// sort order ) is read back in that order. A cluster with more items than the capacity keeps the
// first ones and counts the rest, which shading clamps.

#pragma once

#include "Memory_Helpers.slang"

uint GetClusterItemListStride( uint capacity ) {
    return ( 1 + capacity ) * sizeof( uint );
}

uint LoadClusterItemCount( uint64_t lists, uint capacity, uint cluster ) {
    return min( LoadBufferValue<uint>( lists, cluster * GetClusterItemListStride( capacity ) ), capacity );
}

uint LoadClusterItem( uint64_t lists, uint capacity, uint cluster, uint slot ) {
    return LoadBufferValue<uint>( lists, cluster * GetClusterItemListStride( capacity ) + ( 1 + slot ) * sizeof( uint ) );
}

void StoreClusterItem( uint64_t lists, uint capacity, uint cluster, uint slot, uint item ) {
    StoreBufferValue<uint>( lists, cluster * GetClusterItemListStride( capacity ) + ( 1 + slot ) * sizeof( uint ), item );
}

void StoreClusterItemCount( uint64_t lists, uint capacity, uint cluster, uint count ) {
    StoreBufferValue<uint>( lists, cluster * GetClusterItemListStride( capacity ), count );
}
