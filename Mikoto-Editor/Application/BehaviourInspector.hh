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


#ifndef MIKOTO_EDITOR_BEHAVIOUR_INSPECTOR_HH
#define MIKOTO_EDITOR_BEHAVIOUR_INSPECTOR_HH

#include <Core/Core.hh>

#include <Filesystem/Path.hh>

#include <imgui.h>

namespace mikoto::scene {
    class Actor;
    class World;
    struct BehaviourSlot;
}// namespace mikoto::scene

namespace mikoto::editor {
    struct ScriptClassEntry;

    /**
     * The Inspector's section for an actor's behaviours ( BehaviourComponent ), as Unity draws
     * MonoBehaviours: one header per behaviour with Enabled, its class, its fields from the
     * class's schema, and a warning for components RequireComponent asks for that the actor
     * lacks. Behaviours can be removed or moved up and down.
     */
    class BehaviourInspector final {
    public:
        /** Draws @p actor's behaviours, with the classes of ScriptClassCatalog; returns true when
         * it changed the component.
         */
        static auto Draw( scene::Actor &actor, scene::World &world ) -> bool;

        /** The project's behaviour classes as menu items, under their AddComponentMenu path or
         * their language; returns the one picked. Classes that disallow several are greyed out
         * on an actor that has one.
         */
        MKT_NODISCARD static auto DrawAddMenu( scene::Actor &actor, const ImGuiTextFilter &filter ) -> const ScriptClassEntry *;

        /** Adds @p entry's class to @p actor, and the components its RequireComponent names that
         * the actor lacks ( Unity adds them with the script ).
         */
        static auto AddBehaviour( scene::Actor &actor, const ScriptClassEntry &entry ) -> void;

        /** Adds the behaviour a dropped script file holds: a Lua script or script graph is its
         * class; a C# or C++ file holds the class of its name, as Unity requires. False for a
         * file that is no script.
         */
        static auto AddScript( scene::Actor &actor, const filesystem::Path &script ) -> bool;

        /** The file to open for a slot's class: the Lua script or graph, else the .cs file or
         * the C++ header named after the class; empty when there is none.
         */
        MKT_NODISCARD static auto FindScriptFile( const scene::BehaviourSlot &slot ) -> filesystem::Path;
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_BEHAVIOUR_INSPECTOR_HH
