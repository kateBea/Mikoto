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

#ifndef MIKOTO_PANELS_TILE_PALETTE_PANEL_HH
#define MIKOTO_PANELS_TILE_PALETTE_PANEL_HH

#include <EASTL/string.h>

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/EditorState.hh>
#include <Application/TileTools.hh>
#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    /** What the Tile Palette panel is made with. */
    struct TilePalettePanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The scene's tile maps, the tiles of the current one's sheet, and the tools that paint them in the Scene view. */
    class TilePalettePanel final : public Panel {
    public:
        explicit TilePalettePanel( const TilePalettePanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal usage]
        auto DrawContents() -> void;
        auto DrawMaps( const scene::Actor &current ) -> void;
        auto DrawTools() -> void;
        auto DrawSettings( scene::TilemapComponent &tilemap ) -> void;

        /** The choice between single tiles, edges and mixes, and what it does. */
        auto DrawKinds() -> void;

        /** The edges or mixes that the map has already. */
        auto DrawKnownTiles( const scene::TilemapComponent &tilemap, const scene::SpriteSheet &sheet ) -> void;

        /** The sheet's picture, to mark tiles in. */
        auto DrawSheet( const scene::SpriteSheet &sheet, const ImVec2 &size ) -> void;
        auto DrawMarks( const scene::SpriteSheet &sheet, const core::float2 &corner ) const -> void;

        /** The tiles whose names fit the search. */
        auto DrawFoundTiles( const scene::SpriteSheet &sheet, const ImVec2 &size ) -> void;

        /** What the picked tiles are like: solid, moving. */
        auto DrawTileSettings( scene::TilemapComponent &tilemap, const scene::SpriteSheet &sheet ) -> void;

        /** Takes a frame that was clicked, as the kind of tile wants it. */
        auto PickFrame( const scene::SpriteFrame &frame, bool isRemoving ) -> void;

        /** Takes all frames from one to another. */
        auto PickFrames( const scene::SpriteSheet &sheet, const scene::SpriteFrame &from, const scene::SpriteFrame &to ) -> void;

        /** Forgets tiles that the sheet doesn't have. */
        auto CheckPicked( const scene::SpriteSheet &sheet ) const -> void;

        /** Changes the picked tiles, and what the map knows of them. */
        auto ChangePicked( scene::TilemapComponent &tilemap, const eastl::function<void( scene::TileLegendEntry & )> &change ) -> void;

        MKT_NODISCARD auto GetPickedFrames() const -> const eastl::vector<eastl::string> &;

    private:
        EditorState *mState{};
        ImGuiTextFilter mFilter{};

        core::f32 mZoom{}; /**< screen pixels for one of the sheet's; 0 before it is known */
        eastl::string mMarkStart{}; /**< the frame where the mouse began to mark tiles */

        core::u64 mEditedMap{};
        UndoGestureTracker<TileSnapshot> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_TILE_PALETTE_PANEL_HH
