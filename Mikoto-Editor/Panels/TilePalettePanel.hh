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

    /** The tiles of a map's sheet, and the tools that paint them in the Scene view. */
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
        auto DrawTiles( const scene::SpriteSheet &sheet ) -> void;
        auto DrawPickedTile( scene::TilemapComponent &tilemap, const scene::SpriteSheet &sheet ) -> void;

    private:
        EditorState *mState{};
        ImGuiTextFilter mFilter{};

        core::u64 mEditedMap{};
        UndoGestureTracker<TileSnapshot> mUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_TILE_PALETTE_PANEL_HH
