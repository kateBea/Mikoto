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

#ifndef MIKOTO_SCRIPTING_GAME_GAME_TERRAIN_HH
#define MIKOTO_SCRIPTING_GAME_GAME_TERRAIN_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Scene/World.hh>

namespace mikoto::scripting {

    /** The ground of a scene's terrains for a running game: what it is at a position, digging and
     * painting. Changes stay in memory; nothing is saved. */
    class GameTerrain final {
    public:
        /** The ground at a point. */
        struct Ground {
            core::double3 mPosition{};
            core::float3 mNormal{ 0.0f, 1.0f, 0.0f };
            eastl::string mLayer{};
        };

        /** The ground above or below @p position. None where there is no terrain, or a hole. */
        MKT_NODISCARD static auto FindGround( scene::World &scene, const core::double3 &position ) -> eastl::optional<Ground>;

        /** Lowers the ground by @p depth metres in its middle. @param mask A grey image, or an empty
         * path for a round pit. @return False where there is no terrain. */
        static auto Sculpt( scene::World &scene, const core::double3 &position, core::f32 radius, core::f32 depth, const filesystem::Path &mask ) -> bool;

        /** Paints the material layer called @p layer. @return False where there is no terrain. */
        static auto Paint( scene::World &scene, const core::double3 &position, core::f32 radius, eastl::string_view layer, core::f32 strength ) -> bool;
    };
}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_GAME_TERRAIN_HH
