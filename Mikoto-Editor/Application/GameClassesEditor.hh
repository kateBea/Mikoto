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


#ifndef MIKOTO_EDITOR_GAME_CLASSES_EDITOR_HH
#define MIKOTO_EDITOR_GAME_CLASSES_EDITOR_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>

#include <Core/Core.hh>

#include <Scene/World.hh>

#include <Scripting/Behaviour/BehaviourSchema.hh>
#include <Scripting/Game/GameClasses.hh>

#include <Application/ScriptClassCatalog.hh>

namespace mikoto::editor {

    /** Project Settings > Game classes: the project's Game Instance, default
     * GameMode and GameState, and the open scene's own GameMode and GameState ( Unreal's World
     * Settings override ), each picked among the project's classes of that kind.
     */
    class GameClassesEditor final {
    public:
        /** Draws the project's classes; returns them in the frame they change. */
        MKT_NODISCARD static auto DrawProject( const scripting::GameClasses &classes, eastl::span<const ScriptClassEntry> catalog, bool editable )
                -> eastl::optional<scripting::GameClasses>;

        /** Draws a scene's override; returns it in the frame it changes. */
        MKT_NODISCARD static auto DrawScene( const scene::SceneGameRules &rules, eastl::span<const ScriptClassEntry> catalog, bool editable )
                -> eastl::optional<scene::SceneGameRules>;

    private:
        // [Internal usage]

        /** A combo of the classes of @p kind, with None first; the pick in the frame it changes. */
        MKT_NODISCARD static auto DrawPicker( const char *label, const scene::GameClassReference &current, scripting::BehaviourClassKind kind,
            eastl::span<const ScriptClassEntry> catalog, bool editable ) -> eastl::optional<scene::GameClassReference>;
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_GAME_CLASSES_EDITOR_HH
