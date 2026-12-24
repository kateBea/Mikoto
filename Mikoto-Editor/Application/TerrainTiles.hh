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

#ifndef MIKOTO_EDITOR_APPLICATION_TERRAIN_TILES_HH
#define MIKOTO_EDITOR_APPLICATION_TERRAIN_TILES_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Actor.hh>

namespace mikoto::editor {
    struct EditorState;

    /** Whether @p terrain can be cut into @p side by @p side equal tiles of whole components. */
    MKT_NODISCARD auto CanSplitTerrain( const scene::Actor &terrain, core::u32 side ) -> bool;

    /**
     * Cuts a terrain into side by side actors, which a world partition loads and unloads on their own.
     * The terrain itself becomes the first of them, so what refers to it still finds one. Its edit
     * layers are merged first.
     */
    auto SplitTerrain( EditorState &state, scene::Actor &terrain, core::u32 side ) -> void;

    /** Gives the terrains that touch @p terrain its heights along their shared edges, so a stroke
     * leaves no gap between tiles. Records each change. */
    auto StitchTerrain( EditorState &state, scene::Actor &terrain ) -> void;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TERRAIN_TILES_HH
