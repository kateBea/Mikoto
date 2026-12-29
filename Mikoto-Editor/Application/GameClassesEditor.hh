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
    class SettingsForm;

    /** Project Settings > Game classes: the project's Game Instance, default
     * GameMode and GameState, and the open scene's own GameMode and GameState ( Unreal's World
     * Settings override ), each picked among the project's classes of that kind.
     */
    class GameClassesEditor final {
    public:
        /** Rows for the project's classes; returns them in the frame they change. */
        MKT_NODISCARD static auto DrawProject( SettingsForm &form, const scripting::GameClasses &classes, eastl::span<const ScriptClassEntry> catalog )
                -> eastl::optional<scripting::GameClasses>;

        /** Rows for what a scene has instead; returns it in the frame it changes. */
        MKT_NODISCARD static auto DrawScene( SettingsForm &form, const scene::SceneGameRules &rules, eastl::span<const ScriptClassEntry> catalog )
                -> eastl::optional<scene::SceneGameRules>;

    private:
        // [Internal usage]

        /**
         * A row to pick one of the classes of @p kind, or none.
         * @return Whether another one was picked.
         */
        MKT_NODISCARD static auto DrawPicker( SettingsForm &form, core::cstr nameKey, scene::GameClassReference &picked, scripting::BehaviourClassKind kind,
            eastl::span<const ScriptClassEntry> catalog ) -> bool;
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_GAME_CLASSES_EDITOR_HH
