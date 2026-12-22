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

#ifndef MIKOTO_SCENE_COMPONENTS_SCRIPTING_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_SCRIPTING_COMPONENTS_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Scripting/Script.hh>

namespace mikoto::scene {

    /** One behaviour on an actor: which class, in which language, its saved field
     * values, and whether it runs. The running instance lives in the behaviour system, never here.
     */
    struct BehaviourSlot {
        /** Unique within its component and never reused: the instance scripts' references carry. */
        core::u64 mId{};

        scripting::ScriptLanguage mLanguage{ scripting::ScriptLanguage::eCSharp };

        /** Lua: the script file or script graph, which is the class. C#: the C# project.
         * C++: the scripts' folder ( Assets/Scripts/Cpp ). Relative to the project, as saved
         * ( ProjectScripts resolves it ); an assembly or module file also works.
         */
        filesystem::Path mSource{};

        /** C#: the full type name. C++: the class name. Lua: empty, the file is the class. */
        eastl::string mClassName{};

        /** Field values by field name ( JSON ); fields left out keep the class default. */
        eastl::string mFields{ "{}" };

        bool mEnabled{ true };
    };

    /** The behaviours of an actor, in the order the Inspector shows them ( Unity's several
     * MonoBehaviours on a GameObject ). Plain data: copying it duplicates the behaviours.
     */
    class BehaviourComponent {
    public:
        /** Adds @p slot under a new id; returns the stored slot. */
        auto Add( BehaviourSlot slot ) -> BehaviourSlot &;

        /** Restores a saved slot with its own id ( scene loading ). */
        auto Restore( BehaviourSlot slot ) -> void;

        auto Remove( core::u64 id ) -> bool;

        /** Moves the slot @p id to @p index, clamped to the list. */
        auto Move( core::u64 id, core::usize index ) -> bool;

        /** Changes a slot's class, language or source, which recreates its instance in Play. */
        auto Assign( core::u64 id, scripting::ScriptLanguage language, const filesystem::Path &source, eastl::string_view className ) -> bool;

        auto SetEnabled( core::u64 id, bool enabled ) -> bool;
        auto SetFields( core::u64 id, eastl::string_view fields ) -> bool;

        MKT_NODISCARD auto Find( core::u64 id ) -> BehaviourSlot *;
        MKT_NODISCARD auto Find( core::u64 id ) const -> const BehaviourSlot *;

        MKT_NODISCARD auto GetSlots() const -> eastl::span<const BehaviourSlot>;

        /** Changes with every added, removed, moved or reassigned slot ( not with Enabled or
         * field edits ), so the behaviour system knows when to rebuild the actor's instances.
         */
        MKT_NODISCARD auto GetRevision() const -> core::u64;

    private:
        eastl::vector<BehaviourSlot> mSlots{};
        core::u64 mNextId{ 1 };
        core::u64 mRevision{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_SCRIPTING_COMPONENTS_HH
