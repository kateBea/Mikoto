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

#ifndef MIKOTO_SCRIPTING_BEHAVIOUR_WORLD_SYSTEM_HH
#define MIKOTO_SCRIPTING_BEHAVIOUR_WORLD_SYSTEM_HH

#include <chrono>

#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/WorldSystem.hh>

#include <Scripting/Behaviour/BehaviourEvents.hh>
#include <Scripting/Behaviour/BehaviourRuntime.hh>

namespace mikoto::scene {
    class BehaviourComponent;
}

namespace mikoto::scripting {

    /**
     * Runs a world's behaviours ( BehaviourComponent ) in Unity's order:
     * https://docs.unity3d.com/Manual/ExecutionOrder.html
     *
     *   Awake, OnEnable  when an instance is created in an active actor ( Play start, or later )
     *   FixedUpdate      before each physics step ( WorldSystem::FixedUpdate )
     *   contact messages the last steps' contacts, before Update
     *   Start            before an instance's first Update, after every Awake of its frame
     *   Update           once a frame
     *   LateUpdate       after animation and physics ( WorldSystem::LateUpdate )
     *   OnDisable        when it stops running; OnDestroy when it goes ( after Awake only )
     *
     * Within a message, instances run by execution order, then by creation. Instances follow
     * the components: a slot added, removed or reassigned in Play gets or loses its instance at
     * the next Update. Outside Play only ExecuteInEditMode classes run.
     */
    class BehaviourWorldSystem final : public scene::WorldSystem {
    public:
        auto Attach( scene::World &world ) -> void override;
        auto Detach( scene::World &world ) -> void override;

        auto Update( scene::WorldFrame &frame ) -> void override;
        auto LateUpdate( scene::WorldFrame &frame ) -> void override;
        auto FixedUpdate( scene::WorldFrame &frame, core::f32 step ) -> void override;

        auto OnClear( scene::World &world ) -> void override;
        auto OnActorStoring( scene::World &world, scene::Actor &actor ) -> void override;
        auto OnActorDestroying( scene::World &world, scene::Actor &actor ) -> void override;
        auto OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void override;

        /** Applies a slot's Enabled now, so OnEnable or OnDisable runs before the setter returns. */
        auto RefreshSlot( core::u64 actor, core::u64 slot ) -> void;

        /** Gives a slot's running instance its saved fields again ( Inspector edits in Play ). */
        auto RefreshFields( core::u64 actor, core::u64 slot ) -> void;

        /** Gives a slot's running instance the values of @p fields ( JSON ) and leaves its others alone.
         * The saved fields stay as they are. */
        auto WriteFields( core::u64 actor, core::u64 slot, eastl::string_view fields ) -> void;

        /** Creates and wakes the actor's new behaviours now instead of at the next update: Awake
         * and OnEnable run before this returns.
         */
        auto RefreshActor( core::u64 actor ) -> void;

        /** Creates the behaviours of a new actor and of everything below it now instead of at the
         * next update, so that scripts can reach them and set their fields. They still wake at
         * the next update.
         */
        auto CreateBehaviours( const scene::Actor &root ) -> void;

        /** Calls a method of the running behaviour in @p slot ( IBehaviourInstance::Invoke ); empty as well while there is none. */
        auto Invoke( core::u64 actor, core::u64 slot, eastl::string_view method, eastl::string_view arguments ) -> eastl::optional<eastl::string>;

        /** Sends a message to every running behaviour, or to those of one actor. */
        auto Broadcast( BehaviourMessage message, const void *argument = nullptr ) -> void;
        auto Notify( core::u64 actor, BehaviourMessage message, const void *argument = nullptr ) -> void;

        /** Whether the behaviour in @p slot has its script object, so that writing its fields and calling it does something. */
        MKT_NODISCARD auto HasInstance( core::u64 actor, core::u64 slot ) const -> bool;

        /** The slot's saved fields as they are now, as JSON: the running behaviour's, else the saved. */
        MKT_NODISCARD auto ReadFields( core::u64 actor, const scene::BehaviourSlot &slot ) -> eastl::string;

        /** The scene at @p path joined the world: its behaviours and the others hear of it once
         * the new ones have started.
         */
        auto NotifySceneLoaded( eastl::string_view path ) -> void;

        MKT_NODISCARD auto GetPhase() const -> scene::WorldPhase override;

        /** Recreates scripts whose files change while they run, keeping their fields ( Unity's
         * script reload, Unreal's reinstancing ). The editor turns it on; a shipped game has
         * nothing to reload.
         */
        static auto SetHotReloadEnabled( bool enabled ) -> void;

        /** Tells every playing world that the game stopped running, or runs again. */
        static auto SetApplicationPaused( bool paused ) -> void;

        /** The system running @p world's behaviours, if it has one. */
        MKT_NODISCARD static auto Find( const scene::World &world ) -> BehaviourWorldSystem *;

        static auto Register() -> void;
        static auto Unregister() -> void;

    private:
        friend class BehaviourEvents;

        // [Internal types]
        enum class Session : core::u8 {
            eNone,
            eEdit,
            ePlay,
        };

        struct Instance {
            core::u64 mActor{};
            core::u64 mSlot{};

            // Creation order, the tie-break of execution order.
            core::u64 mSequence{};

            // Language, source and class: a slot reassigned to another class gets a new instance.
            eastl::string mIdentity{};
            eastl::string mClassName{};

            ScriptLanguage mLanguage{ ScriptLanguage::eCSharp };
            BehaviourClassInfo mInfo{};
            eastl::unique_ptr<IBehaviourInstance> mObject{};

            bool mAwake{};
            bool mEnabled{};// OnEnable sent, OnDisable not yet
            bool mStarted{};
            bool mDestroyed{};
        };

        struct ActorEntry {
            core::u64 mRevision{};
            core::u64 mSeen{};
            eastl::vector<Instance *> mInstances{};
        };

        struct PendingActor {
            core::u64 mActor{};
            core::u64 mRevision{};
        };

    private:
        // [Internal usage]
        auto EndSession( scene::World &world ) -> void;
        auto BeginSession( scene::World &world, Session session ) -> void;

        /** Creates and destroys instances so they match the components. */
        auto Synchronize( scene::World &world ) -> void;
        auto Reconcile( scene::World &world, scene::Actor &actor, core::u64 actorId ) -> void;
        auto CreateInstance( scene::World &world, scene::Actor &actor, core::u64 actorId, const scene::BehaviourSlot &slot ) -> void;
        auto DestroyInstance( Instance &instance ) -> void;
        auto DestroyActorInstances( core::u64 actorId ) -> void;

        /** Sends Awake, OnEnable and OnDisable as the slots and actors now require. */
        auto UpdateActivation( scene::World &world ) -> void;
        auto UpdateActivation( scene::World &world, Instance &instance ) -> void;

        auto DispatchContacts( scene::World &world ) -> void;

        /** Tells the world which actors want to hear of their contacts, after that changed. */
        auto UpdateContactListeners( scene::World &world ) -> void;

        /** OnControllerColliderHit, from a contact of @p actor when it is a character. */
        auto DispatchControllerHit( scene::World &world, core::u64 actor, const abi::Collision &collision ) -> void;

        /** Sends @p message to every started, enabled instance that declares it; returns
         * whether any received it.
         */
        auto SendToAll( BehaviourMessage message, const void *argument = nullptr ) -> bool;

        /** The same for the instances of one actor; 0 is no actor. */
        auto SendTo( core::u64 actor, BehaviourMessage message, const void *argument = nullptr ) -> void;
        auto Send( Instance &instance, BehaviourMessage message, const void *argument = nullptr ) -> void;

        /** Every so often, asks the runtimes to reload changed scripts and recreates the
         * instances of each runtime that did.
         */
        auto CheckHotReload( scene::World &world ) -> void;

        /** Replaces each instance of @p runtime's language with one of its current class, with
         * the old instance's field values. Running instances get OnDisable before and OnEnable
         * after; Awake and Start do not run again.
         */
        auto Reinstance( scene::World &world, IBehaviourRuntime &runtime ) -> void;

        /** Counts the messages @p instance implements in mListeners, or takes them out again. */
        auto CountListeners( const Instance &instance, bool added ) -> void;

        /** Whether any instance implements @p message. */
        MKT_NODISCARD auto HasListeners( BehaviourMessage message ) const -> bool;

        /** The actors with an instance that implements @p message. */
        MKT_NODISCARD auto GetListeners( BehaviourMessage message ) const -> eastl::vector<core::u64>;

        /** Keeps mInstances in execution order after orders changed. */
        auto SortInstances() -> void;

        /** Resumes every runtime's coroutines due at @p tick; true if any ran. */
        auto TickRuntimes( scene::World &world, BehaviourTick tick ) -> bool;

        /** Copies the instance list: messages can create or destroy instances. */
        auto TakeSnapshot() -> void;

        /** Frees destroyed instances; only between dispatches. */
        auto Compact() -> void;

    private:
        scene::World *mWorld{};
        Session mSession{ Session::eNone };

        // Execution order: by BehaviourClassInfo::mExecutionOrder, then mSequence.
        eastl::vector<eastl::unique_ptr<Instance>> mInstances{};
        ankerl::unordered_dense::map<core::u64, ActorEntry> mActors{};

        // Instances implementing each message, so what nobody listens to is never looked for.
        eastl::array<core::u32, abi::kBehaviourMessageCount> mListeners{};
        bool mHasNewContactListeners{};
        BehaviourEvents mEvents{ *this };
        eastl::vector<eastl::string> mLoadedScenes{};

        eastl::vector<Instance *> mSnapshot{};
        eastl::vector<PendingActor> mPending{};
        core::u64 mNextSequence{};
        core::u64 mSynchronization{};
        bool mDispatching{};

        // Each runtime's generation when its instances were last made or recreated.
        ankerl::unordered_dense::map<const IBehaviourRuntime *, core::u64> mGenerations{};
        std::chrono::steady_clock::time_point mReloadChecked{};
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_BEHAVIOUR_WORLD_SYSTEM_HH
