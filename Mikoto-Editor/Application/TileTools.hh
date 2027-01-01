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

#ifndef MIKOTO_EDITOR_APPLICATION_TILE_TOOLS_HH
#define MIKOTO_EDITOR_APPLICATION_TILE_TOOLS_HH

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Rhi/Texture.hh>

#include <Scene/Components/SpriteComponents.hh>

namespace mikoto::scene {
    class Actor;
}

namespace mikoto::editor {
    struct EditorState;

    /** What the mouse does to a tile map in the Scene view. */
    enum class TileTool : core::u8 {
        eBrush,
        eRectangle,
        eFill, /**< what is connected and the same, inside the map */
        eEraser,
        ePicker, /**< takes the tile under the mouse for the brush */
        eCount
    };

    /** What is painted: frames of the map's sheet by their names, and how they lie. */
    struct TileToolState {
        TileTool mTool{ TileTool::eBrush };
        bool mEnabled{}; /**< the tool follows the mouse in the Scene view */

        scene::TileKind mKind{ scene::TileKind::eSingle };

        // eSingle: tiles that are painted together, row by row from the top. An empty name leaves its cell as it is.
        core::int2 mStampSize{ 1, 1 };
        eastl::vector<eastl::string> mStamp{};
        scene::TileTurn mTurn{};

        eastl::vector<eastl::string> mEdges{}; /**< eEdges: nine, as scene::TileLegendEntry::mFrames */
        eastl::vector<eastl::string> mMix{};   /**< eMix: a name that is there more often comes up more often */

        // For a tile that is new to the map.
        bool mIsSolid{ true };
        scene::TileMotion mMotion{};
    };

    /** One cell of a pattern. */
    struct TilePatternCell {
        eastl::optional<scene::TileLegendEntry> mTile{}; /**< its symbol says nothing yet; without one the cell stays as it is */
        scene::TileTurn mTurn{};
    };

    /** What the brush paints at once: the tool's tiles, mirrored and turned. Rows go from the top. */
    struct TilePattern {
        core::int2 mSize{};
        eastl::vector<TilePatternCell> mCells{};

        MKT_NODISCARD auto Get( const core::int2 &place ) const -> const TilePatternCell &;
    };

    /** Empty when nothing is picked yet. */
    MKT_NODISCARD auto MakeTilePattern( const TileToolState &tool ) -> TilePattern;

    /** The cell of a pattern's upper left corner when the mouse is at @p cell. */
    MKT_NODISCARD auto GetPatternCorner( const core::int2 &cell, const core::int2 &size ) -> core::int2;

    /** Takes what a map has in a cell for the brush. */
    auto PickTile( TileToolState &tool, const scene::TilemapComponent &tilemap, const core::int2 &cell ) -> void;

    /** Everything about a tile map that its tools change. */
    struct TileSnapshot {
        filesystem::Path mSource{};
        core::f32 mCellSize{};
        core::int2 mFirstCell{};
        eastl::vector<eastl::u32string> mRows{};
        eastl::vector<eastl::string> mTurns{};
        eastl::vector<scene::TileLegendEntry> mLegend{};

        MKT_NODISCARD auto operator==( const TileSnapshot & ) const -> bool = default;
    };

    MKT_NODISCARD auto CaptureTiles( const scene::TilemapComponent &tilemap ) -> TileSnapshot;

    /** One undo step of a tile map that has changed already. */
    auto RecordTiles( EditorState &state, core::u64 actor, core::cstr labelKey, TileSnapshot before, TileSnapshot after ) -> void;

    /** Adds an empty tile map to the scene and selects it. @return Null when the scene doesn't take one. */
    auto CreateTilemap( EditorState &state ) -> scene::Actor *;

    /** What the map knows of a tile, by what it draws; null for one that it has nowhere yet. */
    MKT_NODISCARD auto FindTile( scene::TilemapComponent &tilemap, const scene::TileLegendEntry &tile ) -> scene::TileLegendEntry *;

    /** Where a frame's picture is read at the corners of its cell, clockwise from the upper left. */
    MKT_NODISCARD auto GetTurnedUvs( const scene::SpriteFrame &frame, scene::TileTurn turn ) -> eastl::array<ImVec2, 4>;

    /** The picture of a sheet once it is loaded, else none. */
    MKT_NODISCARD auto GetSheetTexture( const scene::SpriteSheet &sheet ) -> renderer::rhi::TextureHandle;

    /** What the mouse does to a tile map from the button's press to its release; each is one undo step. */
    class TileGesture final {
    public:
        /** Paints the tool state's tiles, or empties cells. */
        auto Begin( EditorState &state, scene::Actor &tilemap, const core::int2 &cell, bool isErasing ) -> void;
        auto Update( EditorState &state, const core::int2 &cell ) -> void;
        auto End( EditorState &state ) -> void;

        MKT_NODISCARD auto IsActive() const -> bool;

        /** Why the tool does nothing here, as a localization key; null when it works. */
        MKT_NODISCARD auto GetProblem() const -> core::cstr;

    private:
        // [Internal usage]
        MKT_NODISCARD auto FindTilemap( const EditorState &state ) const -> scene::TilemapComponent *;

        /** Gives every tile of the pattern its symbol in the map. @return Whether there was one for each. */
        MKT_NODISCARD auto TakeSymbols( scene::TilemapComponent &tilemap ) -> bool;

        /** The pattern's tile for a cell; it repeats in all directions. */
        auto PaintCell( scene::TilemapComponent &tilemap, const core::int2 &cell ) const -> void;
        auto PaintStamp( scene::TilemapComponent &tilemap, const core::int2 &cell ) const -> void;
        auto PaintLine( scene::TilemapComponent &tilemap, core::int2 from, const core::int2 &to ) const -> void;
        auto PaintRectangle( scene::TilemapComponent &tilemap, const core::int2 &from, const core::int2 &to ) const -> void;
        auto Fill( scene::TilemapComponent &tilemap, const core::int2 &start ) const -> void;

    private:
        core::u64 mActor{};
        TileTool mTool{};
        core::cstr mProblem{};

        TilePattern mPattern{};
        core::int2 mCorner{}; /**< the cell of the pattern's upper left corner where the gesture began */
        TileSnapshot mBefore{};

        // Cells: where it began, and where the brush was last.
        core::int2 mStart{};
        core::int2 mLast{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TILE_TOOLS_HH
