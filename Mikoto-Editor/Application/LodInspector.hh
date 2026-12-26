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

#ifndef MIKOTO_EDITOR_LOD_INSPECTOR_HH
#define MIKOTO_EDITOR_LOD_INSPECTOR_HH

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Assets/AssetModel.hh>

namespace mikoto::scene {
    class Actor;
    class MeshComponent;
}

namespace mikoto::editor {

    struct EditorState;

    /**
     * The Inspector's levels of detail of a mesh: how they are chosen, where each takes over on the way
     * from filling the screen to a dot, and the card with pictures at the end. The choices belong to the
     * model and are saved beside it, so every actor with it follows.
     */
    class LodInspector final {
    public:
        auto Draw( EditorState &state, const scene::Actor &actor, const scene::MeshComponent &component ) -> void;

    private:
        // [Internal types]

        /** Where each level starts, as shares of the view's height; entry 0 is 1. */
        struct Borders {
            eastl::array<core::f32, renderer::kMeshMaxLods + 1> mHeights{};
            core::usize mCount{};
        };

    private:
        // [Internal usage]
        auto Select( const EditorState &state, const filesystem::Path &model ) -> void;
        /** Saves the choices beside the model and loads it again with them. */
        auto Apply() -> void;

        auto DrawMode( const Borders &borders ) -> bool;
        auto DrawBar( const Borders &borders, core::f32 current, bool hasCard ) -> bool;
        auto DrawLevels( const renderer::MeshRenderData &mesh, const Borders &borders ) const -> void;
        auto DrawVirtualGeometry( const renderer::MeshRenderData &mesh ) -> bool;
        auto DrawCard( EditorState &state, const scene::MeshComponent &component ) -> bool;

        MKT_NODISCARD auto GetBorders( const EditorState &state, const renderer::MeshRenderData &mesh ) const -> Borders;

    private:
        filesystem::Path mModel{};
        core::u64 mRevision{}; /**< EditorState::mImportSettingsRevision they were read at */
        asset::ImportConfiguration mSettings{};
        core::i32 mDraggedBorder{ -1 };
    };
}

#endif// MIKOTO_EDITOR_LOD_INSPECTOR_HH
