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

#ifndef MIKOTO_EDITOR_APPLICATION_TERRAIN_PATHS_HH
#define MIKOTO_EDITOR_APPLICATION_TERRAIN_PATHS_HH

#include <EASTL/unordered_map.h>

#include <Graphics/Modules/Landscape/TerrainMaps.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::editor {

    /** The spline of a road or river layer, in the terrain's own space. Empty when it's gone. */
    MKT_NODISCARD auto GetTerrainPath( scene::World &scene, scene::Actor &terrain, core::u64 spline ) -> graphics::TerrainPath;

    /** The ground without the roads and rivers themselves, in metres of the terrain's own space: what a
     * spline is laid on. @param uv A position from 0 to 1 across the terrain. */
    MKT_NODISCARD auto GetHeightBelowPaths( const scene::LandscapeComponent &landscape, core::float2 uv ) -> core::f32;

    /** Applies the edit layers of @p terrain again. */
    auto ComposeTerrain( scene::World &scene, scene::Actor &terrain ) -> void;

    /** Keeps roads and rivers on the ground where their splines are while those are edited. */
    class TerrainPathWatch final {
    public:
        /** Call once a frame while the scene is edited. */
        auto Update( scene::World &scene, core::f32 seconds ) -> void;

    private:
        struct Watched {
            // The points of every path layer, as they were applied.
            graphics::TerrainPath mPoints{};
            core::f32 mAge{};
        };

    private:
        const scene::World *mScene{};

        // By landscape actor.
        eastl::unordered_map<core::u64, Watched> mTerrains{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TERRAIN_PATHS_HH
