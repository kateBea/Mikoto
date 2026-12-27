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

// The picture in tiles of 8 x 8 pixels, sorted into lists by what their pixels need ( SurfaceTiles.hh ),
// so that each kind of pixel gets a small shader of its own. A tile may be in several lists: the
// shader of a list skips the pixels that belong to another.
//
// Each list has its indirect dispatch, one group per tile, in rows, because a dispatch may be no
// wider than 65,535 groups:
//
//   group ( x, y ) works on tile y W + x of its list, with W tiles a row

#pragma once

#include "BufferReference.slang"

static const uint kSurfaceTileSize = 8;
static const uint kSurfaceTileRow = 32768;
static const uint kSurfaceTileArgumentStride = 12;

// SurfaceTiles::Lists. The tiles' buffer starts with how many each list holds.
struct SurfaceTileLists {
    uint64_t mTiles;
    uint64_t mArguments;
    uint mListCount;
    uint mCapacity;// tiles a list has room for: the whole picture
};

uint GetSurfaceTileOffset( SurfaceTileLists lists, uint list, uint slot ) {
    return ( lists.mListCount + list * lists.mCapacity + slot ) * sizeof( uint );
}

void AddSurfaceTile( SurfaceTileLists lists, uint list, uint2 tile ) {
    uint slot = InterlockedAddBufferUint( lists.mTiles, list * sizeof( uint ), 1 );
    StoreBufferValue<uint>( lists.mTiles, GetSurfaceTileOffset( lists, list, slot ), tile.x | ( tile.y << 16 ) );

    uint arguments = list * kSurfaceTileArgumentStride;
    InterlockedMaxBufferUint( lists.mArguments, arguments, min( slot + 1, kSurfaceTileRow ) );
    InterlockedMaxBufferUint( lists.mArguments, arguments + sizeof( uint ), slot / kSurfaceTileRow + 1 );
}

// For a list whose shader works on several tiles in each group.
void AddSharedSurfaceTile( SurfaceTileLists lists, uint list, uint2 tile, uint tilesPerGroup ) {
    uint slot = InterlockedAddBufferUint( lists.mTiles, list * sizeof( uint ), 1 );
    StoreBufferValue<uint>( lists.mTiles, GetSurfaceTileOffset( lists, list, slot ), tile.x | ( tile.y << 16 ) );

    uint group = slot / tilesPerGroup;
    uint arguments = list * kSurfaceTileArgumentStride;
    InterlockedMaxBufferUint( lists.mArguments, arguments, min( group + 1, kSurfaceTileRow ) );
    InterlockedMaxBufferUint( lists.mArguments, arguments + sizeof( uint ), group / kSurfaceTileRow + 1 );
}

// The first pixel of a list's tile; false past its end.
bool GetSurfaceTileAt( SurfaceTileLists lists, uint list, uint slot, out uint2 pixel ) {
    pixel = 0;

    if ( slot >= LoadBufferValue<uint>( lists.mTiles, list * sizeof( uint ) ) ) {
        return false;
    }

    uint tile = LoadBufferValue<uint>( lists.mTiles, GetSurfaceTileOffset( lists, list, slot ) );
    pixel = uint2( tile & 0xFFFFu, tile >> 16 ) * kSurfaceTileSize;
    return true;
}

// The first pixel of the tile a group works on; false for a group past the last row's end.
bool GetSurfaceTilePixel( SurfaceTileLists lists, uint list, uint2 group, out uint2 pixel ) {
    return GetSurfaceTileAt( lists, list, group.y * kSurfaceTileRow + group.x, pixel );
}
