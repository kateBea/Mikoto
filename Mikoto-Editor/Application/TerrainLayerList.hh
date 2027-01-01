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

#ifndef MIKOTO_EDITOR_APPLICATION_TERRAIN_LAYER_LIST_HH
#define MIKOTO_EDITOR_APPLICATION_TERRAIN_LAYER_LIST_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Graphics/Modules/Landscape/TerrainMaps.hh>

#include <Scene/Actor.hh>

namespace mikoto::editor {
    struct EditorState;

    /** The edit layers of a terrain: a list with the last applied one on top, and the chosen one's settings. */
    class TerrainLayerList final {
    public:
        auto Draw( EditorState &state, scene::Actor &terrain ) -> void;

    private:
        // [Internal usage]
        using Layers = eastl::vector<graphics::TerrainEditLayer>;

        auto DrawButtons( EditorState &state, scene::Actor &terrain, Layers &layers ) -> bool;
        MKT_NODISCARD static auto DrawRow( graphics::TerrainEditLayer &layer, bool isChosen, bool &wasClicked ) -> bool;
        MKT_NODISCARD static auto DrawPath( EditorState &state, const scene::Actor &terrain, graphics::TerrainEditLayer &layer ) -> bool;
        MKT_NODISCARD static auto DrawErosion( graphics::TerrainEditLayer &layer ) -> bool;

        /** Changes the terrain's layers and applies them; the last layer's removal leaves the ground below. */
        static auto SetLayers( EditorState &state, scene::Actor &terrain, Layers layers ) -> void;

    private:
        // Erosion takes a while, so a terrain with an erosion layer follows once the mouse lets go.
        bool mIsWaiting{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TERRAIN_LAYER_LIST_HH
