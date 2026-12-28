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

#ifndef MIKOTO_EDITOR_APPLICATION_ANIME_MATERIALS_HH
#define MIKOTO_EDITOR_APPLICATION_ANIME_MATERIALS_HH

#include <Core/Core.hh>

#include <EASTL/functional.h>

#include <Application/OpenPbrProperties.hh>

#include <Material/SurfaceMaterial.hh>

#include <Scene/Actor.hh>

namespace mikoto::editor {

    struct EditorState;

    /**
     * The settings of a drawn character's surface ( material::AnimeSettings ) with its textures.
     * @param paintFace Opens the painter for the face shadow map; empty where no actor shows the material.
     * @return True when the material changed.
     */
    auto DrawAnimeProperties( material::SurfaceMaterial &material, const MaterialTextureSlot &textureSlot, const eastl::function<void()> &paintFace ) -> bool;

    /** The first actor whose mesh shows @p material; 0 without one. */
    MKT_NODISCARD auto FindActorWithMaterial( EditorState &state, const material::SurfaceMaterial &material ) -> core::u64;

    /** Whether an actor or one below it shows a mesh with a surface material that isn't drawn yet. */
    MKT_NODISCARD auto CanBecomeAnime( EditorState &state, scene::Actor &actor ) -> bool;

    /**
     * Gives an actor and everything below it the drawn look, in one step to undo. The materials are copies: other
     * instances of the model keep theirs.
     */
    auto MakeAnimeCharacter( EditorState &state, scene::Actor &actor ) -> void;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_ANIME_MATERIALS_HH
