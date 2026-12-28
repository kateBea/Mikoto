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

#ifndef MIKOTO_EDITOR_LANDSCAPE_PANEL_HH
#define MIKOTO_EDITOR_LANDSCAPE_PANEL_HH

#include <Application/SceneUndo.hh>
#include <Application/TerrainBrushInspector.hh>
#include <Application/TerrainGrassInspector.hh>
#include <Application/TerrainLayerList.hh>
#include <Application/TerrainProperties.hh>
#include <Application/TerrainTools.hh>
#include <Application/UndoGestureTracker.hh>

#include <Filesystem/Path.hh>

#include <Panels/Panel.hh>

#include <Renderer/Core/TerrainGeneration.hh>
#include <Renderer/Rhi/Texture.hh>

#include <Scene/World.hh>

namespace mikoto::editor {

    struct EditorState;

    /** What the Landscape panel is made with. */
    struct LandscapePanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Makes, sculpts and paints terrains. */
    class LandscapePanel final : public Panel {
    public:
        explicit LandscapePanel( const LandscapePanelCreateInfo &info );

        auto OnRender( float timeStep ) -> void override;

    private:
        /** Where the heights of the terrain come from: the tabs of its settings. */
        enum class HeightSource : core::usize {
            eFlat,
            eFile,
            eGeneratedNoise,
        };

    private:
        // [Internal usage]
        /** The scene's terrains, to edit another one, and the button for a new one. @return Whether it was pressed. */
        auto DrawTerrains( const scene::Actor &current ) -> bool;

        /** The Manage, Sculpt and Paint tabs. */
        auto DrawModes() -> void;

        /** The terrain's size, heights, noise, import and export. */
        auto DrawManage( scene::Actor &entity ) -> void;

        /** Takes the brush up in the viewport, or puts it away for the Manage tab. */
        auto SetMode( TerrainEditMode mode ) -> void;

        /** Adds a terrain and shows its settings. */
        auto AddTerrain() -> void;

        auto DrawSculpt( scene::Actor &entity ) -> void;
        auto DrawPaint( scene::Actor &entity ) -> void;
        auto DrawMirror() -> void;
        auto DrawSplit( const scene::Actor &entity ) -> void;
        auto DrawExport( const scene::LandscapeComponent &landscape ) -> void;
        auto DrawLayerFiles( scene::LandscapeComponent &landscape ) -> void;
        auto UpdateHeightmapPreview( const eastl::shared_ptr<const asset::Heightmap> &heightmap ) -> void;

    private:
        EditorState *mEditorState{};

        const scene::World *mEditedScene{};
        core::u64 mEditedEntity{};
        UndoGestureTracker<ActorSnapshot> mUndoGesture{};

        // The sculpt and paint tabs change the terrain only, so their steps share its maps.
        UndoGestureTracker<TerrainSnapshot> mTerrainUndoGesture{};

        filesystem::Path mImportPath{};
        eastl::string mEditError{};

        eastl::shared_ptr<const asset::Heightmap> mPreviewSource{};
        renderer::rhi::TextureHandle mHeightmapPreview{};
        eastl::string mPreviewError{};

        eastl::string mMapSaveMessage{};
        bool mPreviewSelected{};
        HeightSource mHeightSource{ HeightSource::eGeneratedNoise };

        // The sculpt and paint tabs.
        TerrainBrushInspector mBrushInspector{};
        TerrainLayerList mLayerList{};
        TerrainGrassInspector mGrassInspector{};
        TerrainLayerPreviews mLayerPreviews{};
        eastl::string mLayerFileMessage{};

        // Mirror: the axis and the half that is copied.
        core::u32 mMirrorAxis{};
        core::u32 mMirrorHalf{};

        // Split: tiles along a side, and whether the button was pressed.
        core::u32 mSplitSide{ 2 };
        bool mWantsSplit{};
    };
}// namespace mikoto::editor

#endif//MIKOTO_EDITOR_LANDSCAPE_PANEL_HH
