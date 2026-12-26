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

#ifndef MIKOTO_SCRIPTING_BEHAVIOUR_RUNTIME_HH
#define MIKOTO_SCRIPTING_BEHAVIOUR_RUNTIME_HH

#include <EASTL/bitset.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Scripting/Script.hh>
#include <Scripting/Behaviour/BehaviourSchema.hh>

#include "MikotoScriptAbi.g.hh"

namespace mikoto::scene {
    class Actor;
    class World;
    struct BehaviourSlot;
}// namespace mikoto::scene

namespace mikoto::scripting {

    // The messages come from ScriptApi.yaml ( Behaviour's messages ), so every language agrees
    // on their order.
    using BehaviourMessage = abi::BehaviourMessage;
    using BehaviourMessages = eastl::bitset<abi::kBehaviourMessageCount>;

    /** The points of a frame where coroutines and awaits resume ( Unity's yield points ). The
     * runtimes' schedulers use the same numbers.
     */
    enum class BehaviourTick : core::u32 {
        eAfterUpdate,
        eAfterFixedUpdate,
        eEndOfFrame,
    };

    /** The name a slot's class goes by in the Inspector and the execution order table: the
     * class name, or the Lua file's stem.
     */
    MKT_NODISCARD auto GetBehaviourClassName( const scene::BehaviourSlot &slot ) -> eastl::string;

    /** What the behaviour system needs to know about a class before it creates an instance. */
    struct BehaviourClassInfo {
        /** The messages the class declares; the others are never sent. */
        BehaviourMessages mMessages{};

        /** Lower runs first ( Unity's DefaultExecutionOrder ); ties keep creation order. */
        core::i32 mExecutionOrder{};

        /** Runs in the editor outside Play ( Unity's ExecuteInEditMode ). */
        bool mExecuteInEditMode{};
    };

    /** One running behaviour, owned by its language's runtime; destroying it releases the
     * script object. The system sends messages in Unity's order and never twice in a row.
     */
    class IBehaviourInstance {
    public:
        /** Runs the message on the script. @p argument is the message's parameter ( ScriptApi.yaml ):
         * an abi::Collision for collisions, the other collider's abi::ActorRef for triggers,
         * nullptr for messages without one. A script error is logged by the runtime, never thrown.
         */
        virtual auto Send( BehaviourMessage message, const void *argument ) -> void = 0;

        /** Applies saved field values ( the slot's JSON ) to the running script: the Inspector
         * edits fields during Play, as Unity's does. Fields that are left out keep what they have.
         */
        virtual auto SetFields( eastl::string_view fields ) -> void = 0;

        /** The script's current field values in the saved form, for hot reload: the new
         * instance gets them. Nothing when it cannot tell ( the slot's saved fields are used ).
         */
        MKT_NODISCARD virtual auto CaptureFields() -> eastl::optional<eastl::string> = 0;

        /** Calls one of the script's own methods, such as a ServerCall or what a replicated field's OnChanged names.
         * @param arguments A JSON array in the saved form; those the method doesn't take are left out.
         * @return What it gives back, in the saved form ( "null" for nothing ). Empty when there is no such method, when
         * the arguments aren't what it takes, or when it failed ( logged ).
         */
        MKT_NODISCARD virtual auto Invoke( eastl::string_view method, eastl::string_view arguments ) -> eastl::optional<eastl::string> = 0;

        virtual ~IBehaviourInstance() = default;
    };

    /** Which script goes on which actor. */
    struct BehaviourCreateInfo {
        scene::World &mWorld;
        scene::Actor &mActor;
        const scene::BehaviourSlot &mSlot;

        /** The behaviour's own reference ( its actor, with the slot id as the instance ). */
        abi::ActorRef mReference{};
    };

    /** A language's side of behaviours: classes described, instances created. Runs on the
     * engine thread, inside a ScriptContext scope for the world.
     */
    class IBehaviourRuntime {
    public:
        /** A world starts running behaviours ( Play, or the editor for ExecuteInEditMode
         * classes ): load what its scripts need.
         */
        virtual auto BeginSession( scene::World &world ) -> void = 0;

        /** Every instance of the session is gone; release what BeginSession loaded. */
        virtual auto EndSession( scene::World &world ) -> void = 0;

        /** Resumes the coroutines and awaits due at this point of the frame; true if any ran
         * ( they can move actors ).
         */
        virtual auto Tick( scene::World &world, BehaviourTick tick ) -> bool = 0;

        /** Reads again the scripts that changed on disk since they loaded ( hot reload ), and
         * counts up GetGeneration when any did. Existing instances keep their old classes until
         * the behaviour system recreates them.
         */
        virtual auto Reload() -> void = 0;

        MKT_NODISCARD virtual auto GetLanguage() const -> ScriptLanguage = 0;

        /** The slot's class, or nothing when it cannot be found or loaded ( logged ). */
        MKT_NODISCARD virtual auto Describe( scene::World &world, const scene::BehaviourSlot &slot ) -> eastl::optional<BehaviourClassInfo> = 0;

        /** A new instance with the slot's field values applied, before Awake; nullptr when it
         * fails ( logged ).
         */
        MKT_NODISCARD virtual auto Create( const BehaviourCreateInfo &info ) -> eastl::unique_ptr<IBehaviourInstance> = 0;

        /** Counts the reloads that changed a class. */
        MKT_NODISCARD virtual auto GetGeneration() const -> core::u64 = 0;

        /** The behaviour and scriptable asset classes @p source declares, with their fields and
         * attributes, for the editor. Works outside any world; a source that changed on disk is
         * read again. Empty when it cannot be read ( logged ).
         */
        MKT_NODISCARD virtual auto ListClasses( const filesystem::Path &source ) -> eastl::vector<BehaviourSchema> = 0;

        virtual ~IBehaviourRuntime() = default;
    };

    /** The runtimes the language services register at Initialize, one per language. */
    class BehaviourRuntimes final {
    public:
        static auto Register( IBehaviourRuntime &runtime ) -> void;
        static auto Unregister( const IBehaviourRuntime &runtime ) -> void;

        MKT_NODISCARD static auto Find( ScriptLanguage language ) -> IBehaviourRuntime *;

        /** The class @p className of @p source ( empty for Lua, whose file is the class ). */
        MKT_NODISCARD static auto FindSchema( ScriptLanguage language, const filesystem::Path &source, eastl::string_view className ) -> eastl::optional<BehaviourSchema>;

        /** Calls @p function with the language, source and schema of every class the open
         * project's scripts have: the C# project, the C++ folder and every Lua file.
         */
        template<typename Function>
        static auto ForEachProjectClass( Function &&function ) -> void {
            for ( const auto &[language, source]: ListProjectSources() ) {
                if ( auto *runtime{ Find( language ) } ) {
                    for ( const auto &schema: runtime->ListClasses( source ) ) {
                        function( language, source, schema );
                    }
                }
            }
        }

        /** A slot for the project's behaviour class called @p className ( Lua: a file's name
         * without extension ) in @p language, or in any; nothing when there is none.
         */
        MKT_NODISCARD static auto MakeSlot( eastl::string_view className, eastl::optional<ScriptLanguage> language = {} ) -> eastl::optional<scene::BehaviourSlot>;

        /** Every registered runtime, for sessions. */
        template<typename Function>
        static auto ForEach( Function &&function ) -> void {
            for ( auto *runtime: GetAll() ) {
                if ( runtime ) {
                    function( *runtime );
                }
            }
        }

    private:
        // [Internal usage]
        static auto GetAll() -> eastl::span<IBehaviourRuntime *const>;
        MKT_NODISCARD static auto ListProjectSources() -> eastl::vector<eastl::pair<ScriptLanguage, filesystem::Path>>;
    };

    /** The bit of @p message in BehaviourMessages. */
    MKT_NODISCARD constexpr auto GetMessageIndex( BehaviourMessage message ) -> core::usize {
        return static_cast<core::usize>( message );
    }

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_BEHAVIOUR_RUNTIME_HH
