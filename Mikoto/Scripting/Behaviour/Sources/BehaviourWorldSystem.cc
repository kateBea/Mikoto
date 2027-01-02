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

#include <algorithm>
#include <exception>

#include <EASTL/algorithm.h>

#include <fmt/format.h>

#include <Core/Profiler.hh>

#include <Engine/RuntimeConsole.hh>

#include <Physics/PhysicSystem.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/ScriptingComponents.hh>

#include <Scripting/Api/ScriptApiBridge.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Api/ScriptGraphics.hh>
#include <Scripting/Behaviour/BehaviourWorldSystem.hh>
#include <Scripting/Behaviour/ExecutionOrder.hh>
#include <Scripting/Game/GameFlow.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting {

    static constexpr eastl::string_view kSystemName{ "Scripting.Behaviours" };

    // How often hot reload looks at the script files.
    static constexpr std::chrono::milliseconds kHotReloadInterval{ 500 };
    static bool sHotReloadEnabled{};
    static constexpr eastl::string_view kConsoleCategory{ "Script" };

    // The contact messages follow ContactEvent's callback order: three collision messages,
    // then three trigger messages.
    static constexpr auto kFirstContactMessage{ BehaviourMessage::eOnCollisionEnter };
    static constexpr core::usize kContactMessageCount{ 6 };

    // Engine-thread state: one system per world.
    static ankerl::unordered_dense::map<const scene::World *, BehaviourWorldSystem *> sSystems{};

    static auto ReportError( eastl::string_view className, BehaviourMessage message, const char *what ) -> void {
        if ( auto *console{ engine::RuntimeConsole::GetPtr() } ) {
            const auto text{ fmt::format( "{}.{}: {}", fmt::string_view{ className.data(), className.size() }, abi::kBehaviourMessageNames[GetMessageIndex( message )], what ) };
            console->AddLog( engine::ConsoleLogLevel::eError, text.c_str(), kConsoleCategory );
        }
    }

    static auto GetIdentity( const scene::BehaviourSlot &slot ) -> eastl::string {
        return fmt::format( "{}|{}|{}", static_cast<core::u32>( slot.mLanguage ), slot.mSource.GetC_Str(), slot.mClassName.c_str() ).c_str();
    }

    static auto GetDisplayName( const scene::BehaviourSlot &slot ) -> eastl::string {
        return slot.mClassName.empty() ? eastl::string{ slot.mSource.GetC_Str() } : slot.mClassName;
    }

    static auto GetFixedStep() -> core::f32 {
        auto *physics{ physics::PhysicSystem::GetPtr() };
        return physics ? physics->GetFixedStep() : 0.0f;
    }

    static auto HasBehaviours( scene::World &world ) -> bool {
        return !world.GetRegistry().view<scene::BehaviourComponent>().empty();
    }

    static auto IsRunning( const auto &instance ) -> bool {
        return !instance.mDestroyed && instance.mEnabled;
    }

    auto BehaviourWorldSystem::GetPhase() const -> scene::WorldPhase {
        return scene::WorldPhase::eScripts;
    }

    auto BehaviourWorldSystem::Register() -> void {
        scene::WorldSystemRegistry::Register( kSystemName, [] { return eastl::make_unique<BehaviourWorldSystem>(); } );
    }

    auto BehaviourWorldSystem::Unregister() -> void {
        scene::WorldSystemRegistry::Unregister( kSystemName );
    }

    auto BehaviourWorldSystem::Find( const scene::World &world ) -> BehaviourWorldSystem * {
        const auto found{ sSystems.find( &world ) };
        return found != sSystems.end() ? found->second : nullptr;
    }

    auto BehaviourWorldSystem::Attach( scene::World &world ) -> void {
        mWorld = &world;
        sSystems[&world] = this;
    }

    auto BehaviourWorldSystem::Detach( scene::World &world ) -> void {
        EndSession( world );
        sSystems.erase( &world );
        mWorld = nullptr;
    }

    auto BehaviourWorldSystem::OnClear( scene::World &world ) -> void {
        // Every actor goes: their behaviours get OnDisable and OnDestroy first, as on unload.
        EndSession( world );
    }

    auto BehaviourWorldSystem::OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void {
        if ( previous == next ) {
            return;
        }

        EndSession( world );

        // Play creates every instance before its first frame, so Awake and OnEnable run first.
        if ( next == scene::WorldState::ePlaying && HasBehaviours( world ) ) {
            BeginSession( world, Session::ePlay );

            ScriptContext::Scope scope{ world };
            Synchronize( world );
            UpdateActivation( world );
            Compact();
        }
    }

    auto BehaviourWorldSystem::OnActorDestroying( scene::World &world, scene::Actor &actor ) -> void {
        if ( mSession == Session::eNone ) {
            return;
        }

        ScriptContext::Scope scope{ world };
        DestroyActorInstances( actor.GetComponent<scene::TagComponent>().GetGuid() );

        if ( !mDispatching ) {
            Compact();
        }
    }

    auto BehaviourWorldSystem::OnActorStoring( scene::World &world, scene::Actor &actor ) -> void {
        const auto found{ mActors.find( actor.GetComponent<scene::TagComponent>().GetGuid() ) };

        if ( mSession == Session::eNone || found == mActors.end() || !actor.HasComponent<scene::BehaviourComponent>() ) {
            return;
        }

        ScriptContext::Scope scope{ world };
        auto &component{ actor.GetComponent<scene::BehaviourComponent>() };

        for ( auto *instance: found->second.mInstances ) {
            if ( instance->mDestroyed || !instance->mObject ) {
                continue;
            }

            if ( const auto fields{ instance->mObject->CaptureFields() } ) {
                component.SetFields( instance->mSlot, *fields );
            }
        }
    }

    auto BehaviourWorldSystem::RefreshActor( const core::u64 actor ) -> void {
        auto *owner{ mSession == Session::eNone || !mWorld ? nullptr : mWorld->FindByID( actor ) };

        if ( !owner || !owner->HasComponent<scene::BehaviourComponent>() ) {
            return;
        }

        ScriptContext::Scope scope{ *mWorld };
        Reconcile( *mWorld, *owner, actor );

        for ( auto *instance: eastl::vector<Instance *>{ mActors[actor].mInstances } ) {
            UpdateActivation( *mWorld, *instance );
        }
    }

    auto BehaviourWorldSystem::CreateBehaviours( const scene::Actor &root ) -> void {
        if ( mSession == Session::eNone || !mWorld ) {
            return;
        }

        ScriptContext::Scope scope{ *mWorld };

        // By identity: a behaviour's constructor is script code, which can change the scene.
        eastl::vector<core::u64> hierarchy{ ScriptContext::GetActorId( root ) };

        for ( core::usize index{}; index < hierarchy.size(); ++index ) {
            const auto id{ hierarchy[index] };
            auto *actor{ mWorld->FindByID( id ) };

            if ( !actor ) {
                continue;
            }

            for ( const auto child: actor->GetComponent<scene::RelationComponent>().GetChildren() ) {
                hierarchy.push_back( child );
            }

            if ( actor->HasComponent<scene::BehaviourComponent>() ) {
                Reconcile( *mWorld, *actor, id );
            }
        }
    }

    auto BehaviourWorldSystem::ReadFields( const core::u64 actor, const scene::BehaviourSlot &slot ) -> eastl::string {
        if ( const auto found{ mActors.find( actor ) }; found != mActors.end() ) {
            for ( auto *instance: found->second.mInstances ) {
                if ( instance->mSlot != slot.mId || !instance->mObject ) {
                    continue;
                }

                if ( auto fields{ instance->mObject->CaptureFields() } ) {
                    return eastl::move( *fields );
                }
            }
        }

        return slot.mFields;
    }

    auto BehaviourWorldSystem::NotifySceneLoaded( const eastl::string_view path ) -> void {
        if ( mSession == Session::ePlay && HasListeners( BehaviourMessage::eOnSceneLoaded ) ) {
            mLoadedScenes.emplace_back( path );
        }
    }

    auto BehaviourWorldSystem::SetApplicationPaused( const bool paused ) -> void {
        for ( auto &[world, system]: sSystems ) {
            if ( system->mSession == Session::ePlay ) {
                ScriptContext::Scope scope{ *system->mWorld };
                system->SendToAll( BehaviourMessage::eOnApplicationPause, &paused );
            }
        }
    }

    auto BehaviourWorldSystem::SetHotReloadEnabled( bool enabled ) -> void {
        sHotReloadEnabled = enabled;
    }

    auto BehaviourWorldSystem::BeginSession( scene::World &world, Session session ) -> void {
        ScriptContext::Register( world );

        // Instances made from here on are of each runtime's current classes.
        BehaviourRuntimes::ForEach( [&]( IBehaviourRuntime &runtime ) {
            runtime.BeginSession( world );
            mGenerations[&runtime] = runtime.GetGeneration();
        } );

        mSession = session;
        mEvents.Reset();
        mLoadedScenes.clear();
    }

    auto BehaviourWorldSystem::CheckHotReload( scene::World &world ) -> void {
        const auto now{ std::chrono::steady_clock::now() };

        if ( !sHotReloadEnabled || now - mReloadChecked < kHotReloadInterval ) {
            return;
        }

        mReloadChecked = now;

        BehaviourRuntimes::ForEach( [&]( IBehaviourRuntime &runtime ) {
            runtime.Reload();
            auto &seen{ mGenerations[&runtime] };

            if ( seen != runtime.GetGeneration() ) {
                seen = runtime.GetGeneration();
                Reinstance( world, runtime );
            }
        } );
    }

    auto BehaviourWorldSystem::Reinstance( scene::World &world, IBehaviourRuntime &runtime ) -> void {
        TakeSnapshot();
        mDispatching = true;

        for ( auto *instance: mSnapshot ) {
            if ( instance->mDestroyed || !instance->mObject || instance->mLanguage != runtime.GetLanguage() ) {
                continue;
            }

            auto *actor{ world.FindByID( instance->mActor ) };
            const auto *saved{ actor && actor->HasComponent<scene::BehaviourComponent>() ? actor->GetComponent<scene::BehaviourComponent>().Find( instance->mSlot ) : nullptr };

            if ( saved == nullptr ) {
                continue;
            }

            // The running values, not the saved ones: what Play changed survives the reload.
            auto slot{ *saved };

            if ( auto fields{ instance->mObject->CaptureFields() } ) {
                slot.mFields = eastl::move( *fields );
            }

            const bool wasEnabled{ instance->mEnabled };

            if ( wasEnabled ) {
                instance->mEnabled = false;
                Send( *instance, BehaviourMessage::eOnDisable );
            }

            instance->mObject.reset();
            auto info{ runtime.Describe( world, slot ) };
            const abi::ActorRef reference{ .mWorld = ScriptContext::GetWorldId( world ), .mActor = instance->mActor, .mInstance = slot.mId };
            instance->mObject = info ? runtime.Create( { .mWorld = world, .mActor = *actor, .mSlot = slot, .mReference = reference } ) : nullptr;

            // The runtime logged why; the record goes at the Compact below.
            if ( !instance->mObject ) {
                instance->mDestroyed = true;
                CountListeners( *instance, false );

                if ( const auto found{ mActors.find( instance->mActor ) }; found != mActors.end() ) {
                    eastl::erase( found->second.mInstances, instance );
                }

                continue;
            }

            if ( const auto order{ ExecutionOrderTable::Find( GetBehaviourClassName( slot ) ) } ) {
                info->mExecutionOrder = *order;
            }

            if ( const auto order{ GameFlowWorldSystem::FindExecutionOrder( world, instance->mActor ) } ) {
                info->mExecutionOrder = *order;
            }

            CountListeners( *instance, false );
            instance->mInfo = *info;
            CountListeners( *instance, true );

            if ( wasEnabled ) {
                instance->mEnabled = true;
                Send( *instance, BehaviourMessage::eOnEnable );
            }
        }

        mDispatching = false;
        SortInstances();
        Compact();
    }

    auto BehaviourWorldSystem::SortInstances() -> void {
        // std's: EASTL's stable_sort copies, and the records are unique_ptrs.
        std::stable_sort( mInstances.begin(), mInstances.end(), []( const auto &a, const auto &b ) {
            return a->mInfo.mExecutionOrder != b->mInfo.mExecutionOrder ? a->mInfo.mExecutionOrder < b->mInfo.mExecutionOrder : a->mSequence < b->mSequence;
        } );
    }

    auto BehaviourWorldSystem::EndSession( scene::World &world ) -> void {
        if ( mSession == Session::eNone ) {
            return;
        }

        {
            ScriptContext::Scope scope{ world };

            if ( mSession == Session::ePlay ) {
                SendToAll( BehaviourMessage::eOnApplicationQuit );
            }

            TakeSnapshot();

            for ( auto *instance: mSnapshot ) {
                DestroyInstance( *instance );
            }
        }

        mInstances.clear();
        mActors.clear();
        mSnapshot.clear();

        BehaviourRuntimes::ForEach( [&]( IBehaviourRuntime &runtime ) { runtime.EndSession( world ); } );
        ScriptGraphics::EndSession( world );
        ScriptContext::Unregister( world );
        mSession = Session::eNone;
    }

    auto BehaviourWorldSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &world{ frame.mWorld };

        // Simulate runs physics only. In the editor a session exists only while the world has
        // behaviours, and then runs only ExecuteInEditMode classes.
        if ( frame.mState == scene::WorldState::eSimulating ) {
            return;
        }

        // A world without behaviours has no session: nothing is loaded for it. One that gains
        // its first in Play starts one here.
        if ( mSession == Session::eNone ) {
            if ( !HasBehaviours( world ) ) {
                return;
            }

            BeginSession( world, frame.mState == scene::WorldState::eIdle ? Session::eEdit : Session::ePlay );
        }
        else if ( mSession == Session::eEdit && !HasBehaviours( world ) ) {
            EndSession( world );
            return;
        }

        ScriptContext::Scope scope{ world };
        ScriptContext::Advance( world, GetFixedStep() );
        ScriptGraphics::BeginUpdate( world );

        CheckHotReload( world );
        Synchronize( world );
        UpdateActivation( world );
        UpdateContactListeners( world );
        DispatchContacts( world );

        if ( mSession == Session::ePlay ) {
            mEvents.Dispatch( world );
        }

        // Every new instance's Start runs before any Update of the frame.
        TakeSnapshot();
        mDispatching = true;

        for ( auto *instance: mSnapshot ) {
            if ( IsRunning( *instance ) && !instance->mStarted ) {
                instance->mStarted = true;
                Send( *instance, BehaviourMessage::eStart );
            }
        }

        mDispatching = false;

        for ( const auto &path: eastl::exchange( mLoadedScenes, {} ) ) {
            SendToAll( BehaviourMessage::eOnSceneLoaded, path.c_str() );
        }

        SendToAll( BehaviourMessage::eUpdate );
        TickRuntimes( world, BehaviourTick::eAfterUpdate );
        Compact();
    }

    auto BehaviourWorldSystem::FixedUpdate( scene::WorldFrame &frame, core::f32 step ) -> bool {
        ( void )step;

        if ( mSession != Session::ePlay ) {
            return false;
        }

        ScriptContext::Scope scope{ frame.mWorld };
        ScriptContext::FixedScope fixed{ frame.mWorld };

        const auto fixedRan{ SendToAll( BehaviourMessage::eFixedUpdate ) };
        const auto coroutinesRan{ TickRuntimes( frame.mWorld, BehaviourTick::eAfterFixedUpdate ) };
        Compact();

        return fixedRan || coroutinesRan;
    }

    auto BehaviourWorldSystem::LateUpdate( scene::WorldFrame &frame ) -> void {
        if ( mSession == Session::eNone || frame.mState == scene::WorldState::eSimulating ) {
            return;
        }

        ScriptContext::Scope scope{ frame.mWorld };

        // A camera that follows what moved changes transforms after the world computed them; so
        // can a coroutine waiting for the end of the frame.
        const auto lateRan{ SendToAll( BehaviourMessage::eLateUpdate ) };
        const auto endOfFrameRan{ TickRuntimes( frame.mWorld, BehaviourTick::eEndOfFrame ) };

        if ( lateRan || endOfFrameRan ) {
            frame.mTransformsChanged = true;
        }

        Compact();
    }

    auto BehaviourWorldSystem::RefreshSlot( core::u64 actor, core::u64 slot ) -> void {
        if ( mSession == Session::eNone || !mWorld ) {
            return;
        }

        const auto found{ mActors.find( actor ) };

        if ( found == mActors.end() ) {
            return;
        }

        ScriptContext::Scope scope{ *mWorld };

        for ( auto *instance: found->second.mInstances ) {
            if ( instance->mSlot == slot ) {
                UpdateActivation( *mWorld, *instance );
            }
        }
    }

    auto BehaviourWorldSystem::RefreshFields( core::u64 actor, core::u64 slot ) -> void {
        if ( mSession == Session::eNone || !mWorld ) {
            return;
        }

        const auto found{ mActors.find( actor ) };
        auto *owner{ mWorld->FindByID( actor ) };

        if ( found == mActors.end() || owner == nullptr || !owner->HasComponent<scene::BehaviourComponent>() ) {
            return;
        }

        const auto *saved{ owner->GetComponent<scene::BehaviourComponent>().Find( slot ) };

        if ( saved == nullptr ) {
            return;
        }

        WriteFields( actor, slot, saved->mFields );
    }

    auto BehaviourWorldSystem::WriteFields( const core::u64 actor, const core::u64 slot, const eastl::string_view fields ) -> void {
        const auto found{ mSession == Session::eNone || !mWorld ? mActors.end() : mActors.find( actor ) };

        if ( found == mActors.end() ) {
            return;
        }

        ScriptContext::Scope scope{ *mWorld };

        for ( auto *instance: found->second.mInstances ) {
            if ( instance->mSlot == slot && instance->mObject && !instance->mDestroyed ) {
                instance->mObject->SetFields( fields );
            }
        }
    }

    auto BehaviourWorldSystem::Invoke( const core::u64 actor, const core::u64 slot, const eastl::string_view method, const eastl::string_view arguments ) -> eastl::optional<eastl::string> {
        const auto found{ mSession != Session::ePlay || !mWorld ? mActors.end() : mActors.find( actor ) };

        if ( found == mActors.end() ) {
            return eastl::nullopt;
        }

        ScriptContext::Scope scope{ *mWorld };

        for ( auto *instance: found->second.mInstances ) {
            if ( instance->mSlot == slot && instance->mObject && !instance->mDestroyed ) {
                return instance->mObject->Invoke( method, arguments );
            }
        }

        return eastl::nullopt;
    }

    auto BehaviourWorldSystem::Broadcast( const BehaviourMessage message, const void *argument ) -> void {
        if ( mSession == Session::ePlay && mWorld ) {
            ScriptContext::Scope scope{ *mWorld };
            SendToAll( message, argument );
        }
    }

    auto BehaviourWorldSystem::Notify( const core::u64 actor, const BehaviourMessage message, const void *argument ) -> void {
        if ( mSession == Session::ePlay && mWorld ) {
            ScriptContext::Scope scope{ *mWorld };
            SendTo( actor, message, argument );
        }
    }

    auto BehaviourWorldSystem::HasInstance( const core::u64 actor, const core::u64 slot ) const -> bool {
        const auto found{ mActors.find( actor ) };

        return found != mActors.end() && eastl::any_of( found->second.mInstances.begin(), found->second.mInstances.end(), [&]( const Instance *instance ) {
            return instance->mSlot == slot && instance->mObject && !instance->mDestroyed;
        } );
    }

    auto BehaviourWorldSystem::Synchronize( scene::World &world ) -> void {
        MKT_BEGIN_PROFILER();

        // Collect first: creating instances runs script code, which can change the registry.
        ++mSynchronization;
        mPending.clear();

        for ( auto [handle, component, tag]: world.GetRegistry().view<scene::BehaviourComponent, scene::TagComponent>().each() ) {
            auto &entry{ mActors[tag.GetGuid()] };
            entry.mSeen = mSynchronization;

            // A new entry starts at revision zero; a new component never is ( Add counts ).
            if ( entry.mRevision != component.GetRevision() ) {
                mPending.push_back( { .mActor = tag.GetGuid(), .mRevision = component.GetRevision() } );
            }
        }

        // Actors that lost their component ( removing the actor already destroyed its instances ).
        for ( auto &[actorId, entry]: mActors ) {
            if ( entry.mSeen != mSynchronization ) {
                mPending.push_back( { .mActor = actorId } );
            }
        }

        for ( const auto &pending: mPending ) {
            auto *actor{ world.FindByID( pending.mActor ) };

            if ( actor == nullptr || !actor->HasComponent<scene::BehaviourComponent>() ) {
                DestroyActorInstances( pending.mActor );
                mActors.erase( pending.mActor );
                continue;
            }

            Reconcile( world, *actor, pending.mActor );
        }
    }

    auto BehaviourWorldSystem::Reconcile( scene::World &world, scene::Actor &actor, core::u64 actorId ) -> void {
        auto &entry{ mActors[actorId] };
        entry.mRevision = actor.GetComponent<scene::BehaviourComponent>().GetRevision();

        // Drop the instances whose slot is gone or now holds another class.
        for ( auto *instance: eastl::vector<Instance *>{ entry.mInstances } ) {
            const auto *slot{ actor.GetComponent<scene::BehaviourComponent>().Find( instance->mSlot ) };

            if ( slot == nullptr || GetIdentity( *slot ) != instance->mIdentity ) {
                DestroyInstance( *instance );
            }
        }

        // Copy the slots: creating an instance runs script code that can change the component.
        const auto slots{ actor.GetComponent<scene::BehaviourComponent>().GetSlots() };
        const eastl::vector<scene::BehaviourSlot> wanted{ slots.begin(), slots.end() };

        for ( const auto &slot: wanted ) {
            const auto existing{ eastl::find_if( entry.mInstances.begin(), entry.mInstances.end(), [&]( const Instance *instance ) { return instance->mSlot == slot.mId; } ) };

            if ( existing == entry.mInstances.end() ) {
                CreateInstance( world, actor, actorId, slot );
            }
        }
    }

    auto BehaviourWorldSystem::CreateInstance( scene::World &world, scene::Actor &actor, core::u64 actorId, const scene::BehaviourSlot &slot ) -> void {
        auto *runtime{ BehaviourRuntimes::Find( slot.mLanguage ) };

        if ( runtime == nullptr ) {
            ReportError( GetDisplayName( slot ), BehaviourMessage::eAwake, "no runtime for this language" );
            return;
        }

        auto info{ runtime->Describe( world, slot ) };

        // The runtime logged why; the slot is tried again when the component changes.
        if ( !info ) {
            return;
        }

        // The project's table wins over the class's attribute, as in Unity; the game layer
        // ( GameFlow.hh ) runs before every level behaviour whatever its classes say.
        if ( const auto order{ ExecutionOrderTable::Find( GetBehaviourClassName( slot ) ) } ) {
            info->mExecutionOrder = *order;
        }

        if ( const auto order{ GameFlowWorldSystem::FindExecutionOrder( world, actorId ) } ) {
            info->mExecutionOrder = *order;
        }

        if ( mSession == Session::eEdit && !info->mExecuteInEditMode ) {
            return;
        }

        const abi::ActorRef reference{ .mWorld = ScriptContext::GetWorldId( world ), .mActor = actorId, .mInstance = slot.mId };
        auto object{ runtime->Create( { .mWorld = world, .mActor = actor, .mSlot = slot, .mReference = reference } ) };

        if ( !object ) {
            return;
        }

        auto instance{ eastl::make_unique<Instance>() };
        instance->mActor = actorId;
        instance->mSlot = slot.mId;
        instance->mSequence = mNextSequence++;
        instance->mIdentity = GetIdentity( slot );
        instance->mClassName = GetDisplayName( slot );
        instance->mLanguage = slot.mLanguage;
        instance->mInfo = *info;
        instance->mObject = eastl::move( object );

        // Insert after every instance that runs before or with it.
        const auto position{ eastl::upper_bound( mInstances.begin(), mInstances.end(), instance, []( const auto &a, const auto &b ) {
            return a->mInfo.mExecutionOrder != b->mInfo.mExecutionOrder ? a->mInfo.mExecutionOrder < b->mInfo.mExecutionOrder : a->mSequence < b->mSequence;
        } ) };

        CountListeners( *instance, true );
        mActors[actorId].mInstances.push_back( instance.get() );
        mInstances.insert( position, eastl::move( instance ) );
    }

    auto BehaviourWorldSystem::DestroyInstance( Instance &instance ) -> void {
        if ( instance.mDestroyed ) {
            return;
        }

        if ( instance.mEnabled ) {
            instance.mEnabled = false;
            Send( instance, BehaviourMessage::eOnDisable );
        }

        if ( instance.mAwake ) {
            Send( instance, BehaviourMessage::eOnDestroy );
        }

        // Released now; the record stays until Compact, so running loops can skip it.
        instance.mDestroyed = true;
        instance.mObject.reset();
        CountListeners( instance, false );

        if ( const auto found{ mActors.find( instance.mActor ) }; found != mActors.end() ) {
            eastl::erase( found->second.mInstances, &instance );
        }
    }

    auto BehaviourWorldSystem::DestroyActorInstances( core::u64 actorId ) -> void {
        const auto found{ mActors.find( actorId ) };

        if ( found == mActors.end() ) {
            return;
        }

        for ( auto *instance: eastl::vector<Instance *>{ found->second.mInstances } ) {
            DestroyInstance( *instance );
        }

        // Forget the actor, so a component restored by undo rebuilds its instances.
        mActors.erase( actorId );
    }

    auto BehaviourWorldSystem::UpdateActivation( scene::World &world ) -> void {
        TakeSnapshot();
        mDispatching = true;

        for ( auto *instance: mSnapshot ) {
            UpdateActivation( world, *instance );
        }

        mDispatching = false;
    }

    auto BehaviourWorldSystem::UpdateActivation( scene::World &world, Instance &instance ) -> void {
        if ( instance.mDestroyed ) {
            return;
        }

        auto *actor{ world.FindByID( instance.mActor ) };
        const auto hasComponent{ actor && actor->HasComponent<scene::BehaviourComponent>() };
        const auto *slot{ hasComponent ? actor->GetComponent<scene::BehaviourComponent>().Find( instance.mSlot ) : nullptr };

        // Synchronize removes the instance at the next update.
        if ( slot == nullptr ) {
            return;
        }

        const auto active{ api::Actor::GetActiveInHierarchy( *actor ) };

        // Awake waits for an active actor, as Unity's does, and runs even for a disabled behaviour.
        if ( !instance.mAwake ) {
            if ( !active ) {
                return;
            }

            instance.mAwake = true;
            Send( instance, BehaviourMessage::eAwake );

            // Awake may have destroyed the actor or disabled the behaviour: read both again.
            if ( instance.mDestroyed ) {
                return;
            }

            UpdateActivation( world, instance );
            return;
        }

        const auto wanted{ active && slot->mEnabled };

        if ( wanted == instance.mEnabled ) {
            return;
        }

        instance.mEnabled = wanted;
        Send( instance, wanted ? BehaviourMessage::eOnEnable : BehaviourMessage::eOnDisable );
    }

    auto BehaviourWorldSystem::DispatchContacts( scene::World &world ) -> void {
        const auto events{ world.GetContactEvents() };

        if ( events.empty() ) {
            return;
        }

        mDispatching = true;
        const auto worldId{ ScriptContext::GetWorldId( world ) };

        for ( const auto &event: events ) {
            const auto message{ static_cast<BehaviourMessage>( static_cast<core::u32>( kFirstContactMessage ) + event.GetCallbackIndex() ) };

            // Each side hears about the other: B sees the normal and relative velocity reversed.
            for ( const auto side: { 1.0f, -1.0f } ) {
                const auto self{ side > 0.0f ? event.mEntityA : event.mEntityB };
                const auto other{ side > 0.0f ? event.mEntityB : event.mEntityA };
                const auto found{ mActors.find( self ) };

                if ( found == mActors.end() ) {
                    continue;
                }

                // Collisions carry the contact; triggers the other collider.
                const abi::ActorRef otherReference{ .mWorld = worldId, .mActor = other };
                abi::Collision collision{ .mActor = otherReference };
                api::ToAbi( core::float3{ event.mPoint }, collision.mPoint );
                api::ToAbi( event.mNormal * side, collision.mNormal );
                api::ToAbi( event.mRelativeVelocity * side, collision.mRelativeVelocity );
                const void *argument{ event.mIsTrigger ? static_cast<const void *>( &otherReference ) : static_cast<const void *>( &collision ) };

                SendTo( self, message, argument );

                if ( !event.mIsTrigger && event.mType != physics::ContactEvent::Type::eExit && HasListeners( BehaviourMessage::eOnControllerColliderHit ) ) {
                    DispatchControllerHit( world, self, collision );
                }
            }
        }

        mDispatching = false;
    }

    auto BehaviourWorldSystem::DispatchControllerHit( scene::World &world, const core::u64 actor, const abi::Collision &collision ) -> void {
        const auto *character{ world.FindByID( actor ) };

        if ( !character || !character->HasComponent<scene::CharacterControllerComponent>() ) {
            return;
        }

        // The collision sees the other move toward the character: the character goes the other way.
        const auto normal{ -api::FromAbi( collision.mNormal ) };
        const auto motion{ -api::FromAbi( collision.mRelativeVelocity ) };
        const auto speed{ glm::length( motion ) };

        abi::ControllerHit hit{ .mActor = collision.mActor, .mPoint = collision.mPoint };
        api::ToAbi( normal, hit.mNormal );
        api::ToAbi( speed > 0.0f ? motion / speed : core::float3{}, hit.mMoveDirection );
        SendTo( actor, BehaviourMessage::eOnControllerColliderHit, &hit );
    }

    // The messages that DispatchContacts sends.
    static auto HearsContacts( const BehaviourClassInfo &info ) -> bool {
        const auto first{ static_cast<core::usize>( kFirstContactMessage ) };
        bool hears{ info.mMessages.test( static_cast<core::usize>( BehaviourMessage::eOnControllerColliderHit ) ) };

        for ( core::usize index{}; index < kContactMessageCount; ++index ) {
            hears |= info.mMessages.test( first + index );
        }

        return hears;
    }

    auto BehaviourWorldSystem::UpdateContactListeners( scene::World &world ) -> void {
        if ( !eastl::exchange( mHasNewContactListeners, false ) ) {
            return;
        }

        physics::ContactListeners listeners{};

        for ( const auto &[actor, entry]: mActors ) {
            if ( eastl::any_of( entry.mInstances.begin(), entry.mInstances.end(), []( const Instance *instance ) { return HearsContacts( instance->mInfo ); } ) ) {
                listeners.insert( actor );
            }
        }

        world.SetContactListeners( eastl::move( listeners ) );
    }

    auto BehaviourWorldSystem::CountListeners( const Instance &instance, const bool added ) -> void {
        mHasNewContactListeners |= HearsContacts( instance.mInfo );

        for ( core::usize index{}; index < mListeners.size(); ++index ) {
            if ( instance.mInfo.mMessages.test( index ) ) {
                mListeners[index] += added ? 1 : -1;
            }
        }
    }

    auto BehaviourWorldSystem::HasListeners( const BehaviourMessage message ) const -> bool {
        return mListeners[GetMessageIndex( message )] != 0;
    }

    auto BehaviourWorldSystem::GetListeners( const BehaviourMessage message ) const -> eastl::vector<core::u64> {
        eastl::vector<core::u64> actors{};

        if ( !HasListeners( message ) ) {
            return actors;
        }

        for ( const auto &[actor, entry]: mActors ) {
            if ( eastl::any_of( entry.mInstances.begin(), entry.mInstances.end(), [&]( const Instance *instance ) { return instance->mInfo.mMessages.test( GetMessageIndex( message ) ); } ) ) {
                actors.push_back( actor );
            }
        }

        return actors;
    }

    auto BehaviourWorldSystem::SendTo( const core::u64 actor, const BehaviourMessage message, const void *argument ) -> void {
        const auto found{ HasListeners( message ) ? mActors.find( actor ) : mActors.end() };

        if ( found == mActors.end() ) {
            return;
        }

        const auto outer{ eastl::exchange( mDispatching, true ) };

        for ( auto *instance: eastl::vector<Instance *>{ found->second.mInstances } ) {
            if ( IsRunning( *instance ) && instance->mStarted ) {
                Send( *instance, message, argument );
            }
        }

        mDispatching = outer;
    }

    auto BehaviourWorldSystem::SendToAll( BehaviourMessage message, const void *argument ) -> bool {
        if ( !HasListeners( message ) ) {
            return false;
        }

        TakeSnapshot();
        mDispatching = true;
        bool sent{};

        for ( auto *instance: mSnapshot ) {
            if ( IsRunning( *instance ) && instance->mStarted && instance->mInfo.mMessages.test( GetMessageIndex( message ) ) ) {
                Send( *instance, message, argument );
                sent = true;
            }
        }

        mDispatching = false;
        return sent;
    }

    auto BehaviourWorldSystem::Send( Instance &instance, BehaviourMessage message, const void *argument ) -> void {
        if ( !instance.mObject || !instance.mInfo.mMessages.test( GetMessageIndex( message ) ) ) {
            return;
        }

        // Runtimes report script errors themselves; this catches engine exceptions a script call
        // let through, so one behaviour cannot stop the others.
        try {
            instance.mObject->Send( message, argument );
        }
        catch ( const std::exception &exception ) {
            ReportError( instance.mClassName, message, exception.what() );
        }
    }

    auto BehaviourWorldSystem::TickRuntimes( scene::World &world, BehaviourTick tick ) -> bool {
        bool ran{};
        mDispatching = true;

        BehaviourRuntimes::ForEach( [&]( IBehaviourRuntime &runtime ) {
            try {
                ran |= runtime.Tick( world, tick );
            }
            catch ( const std::exception &exception ) {
                ReportError( "coroutines", BehaviourMessage::eUpdate, exception.what() );
            }
        } );

        mDispatching = false;
        return ran;
    }

    auto BehaviourWorldSystem::TakeSnapshot() -> void {
        mSnapshot.clear();

        for ( auto &instance: mInstances ) {
            mSnapshot.push_back( instance.get() );
        }
    }

    auto BehaviourWorldSystem::Compact() -> void {
        eastl::erase_if( mInstances, []( const eastl::unique_ptr<Instance> &instance ) { return instance->mDestroyed; } );
        mSnapshot.clear();
    }

}// namespace mikoto::scripting
