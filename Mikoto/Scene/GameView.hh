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

// What a game shows of a world: the main camera's view, as the built game, the editor's game
// view and pointer picking all need it.

#ifndef MIKOTO_SCENE_GAME_VIEW_HH
#define MIKOTO_SCENE_GAME_VIEW_HH

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Math/Bounds.hh>

#include <Scene/SceneCamera.hh>

namespace mikoto::scene {

    class World;

    /** Makes @p camera show what @p world's main camera sees in a view of @p size: its lens, its
     * actor's pose and the camera shakes. A camera with a fixed aspect ratio keeps it.
     * @return false, leaving @p camera as it was, when the world has no main camera.
     */
    auto UpdateGameView( const World &world, const core::float2 &size, SceneCamera &camera ) -> bool;

    /** The box around the meshes of the actor @p id and of its children, relative to the world's
     * origin as cameras are; invalid when they have none.
     */
    MKT_NODISCARD auto GetActorBounds( const World &world, core::u64 id ) -> math::Bounds;

    /** Whether any of @p bounds can be in @p camera's view; what is in front of it is not looked at. */
    MKT_NODISCARD auto IsInView( const Camera &camera, const math::Bounds &bounds ) -> bool;

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_GAME_VIEW_HH
