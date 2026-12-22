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

#include <EASTL/vector.h>

#include <Application/SceneUndo.hh>
#include <Application/UndoGestureTracker.hh>

#include <FileSystem/Path.hh>

#include <Panels/Panel.hh>

#include <Renderer/Core/TerrainGeneration.hh>
#include <Renderer/Rhi/Texture.hh>

#include <Scene/World.hh>

namespace mikoto::editor {

    struct EditorState;

    struct LandscapePanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    class LandscapePanel final : public Panel {
    public:
        explicit LandscapePanel( const LandscapePanelCreateInfo &info );

        auto OnRender( float timeStep ) -> void override;

    private:
        // [Internal usage]
        auto DrawBrushControls( scene::Actor &entity ) -> void;
        auto UpdateHeightmapPreview( const eastl::shared_ptr<const asset::Heightmap> &heightmap ) -> void;

    private:
        EditorState *mEditorState{};

        const scene::World *mEditedScene{};
        core::u64 mEditedEntity{};
        UndoGestureTracker<ActorSnapshot> mUndoGesture{};

        filesystem::Path mImportPath{};
        eastl::string mEditError{};

        eastl::shared_ptr<const asset::Heightmap> mPreviewSource{};
        renderer::rhi::TextureHandle mHeightmapPreview{};
        eastl::string mPreviewError{};

        eastl::string mMapSaveMessage{};
        bool mPreviewSelected{};
        bool mSelectGeneratedNoise{ true };
        eastl::array<asset::AssetHandle<asset::Texture>, 3> mLayerPreviews{};
        asset::AssetHandle<asset::Model> mGrassMeshPreview{};
        eastl::vector<asset::AssetHandle<asset::Model>> mGrassMeshVariantPreviews{};
    };
}// namespace mikoto::editor

#endif//MIKOTO_EDITOR_LANDSCAPE_PANEL_HH
