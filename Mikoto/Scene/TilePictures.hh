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

#ifndef MIKOTO_SCENE_TILE_PICTURES_HH
#define MIKOTO_SCENE_TILE_PICTURES_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Components/SpriteComponents.hh>

namespace mikoto::scene {

    /** What a cell of a tile map shows. */
    struct TilePicture {
        const SpriteFrame *mFrame{}; /**< null for an empty cell, or a frame that the sheet doesn't have */
        const TileLegendEntry *mTile{};
        TileTurn mTurn{};
    };

    /** Finds the pictures of a tile map's cells. It looks up the legend once and is made for reading many cells; the map and its
     * sheet have to stay as they are meanwhile. */
    class TilePictures final {
    public:
        TilePictures( const TilemapComponent &tilemap, const SpriteSheet &sheet );

        MKT_NODISCARD auto Find( core::i32 x, core::i32 y ) const -> TilePicture;

    private:
        // [Internal types]
        struct Tile {
            const TileLegendEntry *mEntry{};
            eastl::vector<const SpriteFrame *> mFrames{};
        };

    private:
        const TilemapComponent &mTilemap;
        ankerl::unordered_dense::map<core::u32, Tile> mTiles{}; /**< by symbol */
    };

    /** Which of nine edge frames fits, by whether the neighbors are the same tile. */
    MKT_NODISCARD auto GetEdgeFrame( bool hasLeft, bool hasRight, bool hasUp, bool hasDown ) -> core::usize;

    /** How far the picture of a moving tile is from its first one at @p time, in the sheet's UVs. */
    MKT_NODISCARD auto GetMotionOffset( const TileMotion &motion, const SpriteFrame &frame, core::f64 time ) -> core::float2;

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_TILE_PICTURES_HH
