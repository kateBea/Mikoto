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

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <EASTL/algorithm.h>

#include <Animation/AnimationWorld.hh>

#include <Core/Profiler.hh>

#include <Particles/ParticleSimulatorComponent.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/Components/AudioRuntime.hh>
#include <Scene/Components/VideoScreen.hh>
#include <Scene/GameView.hh>
#include <Scene/TagsAndLayers.hh>
#include <Scene/World.hh>

#include <Scripting/Behaviour/BehaviourEvents.hh>
#include <Scripting/Behaviour/BehaviourWorldSystem.hh>
#include <Scripting/ScriptingService.hh>

#include <Sequencer/SequencePlayerSystem.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting {

    // In a 2D scene the pointer touches what is within this distance of it, in metres.
    static constexpr core::f32 kPointerRadius2D{ 0.01f };

    // A 2D scene lies on the plane z = 0; a view direction flatter than this never meets it.
    static constexpr core::f32 kMinPlaneSlope{ 1.0e-6f };

    BehaviourEvents::BehaviourEvents( BehaviourWorldSystem &system )
        : mSystem{ system } {
    }

    auto BehaviourEvents::Reset() -> void {
        mFocused.reset();
        mFamilies.clear();
        mVisible.clear();
        mHovered = 0;
        mPressed = 0;
        mSounds.clear();
        mVideos.clear();
        mParticles.clear();
    }

    auto BehaviourEvents::Dispatch( scene::World &world ) -> void {
        MKT_BEGIN_PROFILER();

        DispatchFocus();
        DispatchHierarchy( world );
        DispatchVisibility( world );
        DispatchPointer( world );
        DispatchJointBreaks( world );
        DispatchBreakages( world );
        DispatchPlayback( world );
        DispatchAnimation( world );
        DispatchSequences( world );
    }

    auto BehaviourEvents::DispatchFocus() -> void {
        const bool focused{ api::Input::GetHasFocus() };

        if ( mFocused && *mFocused != focused ) {
            mSystem.SendToAll( BehaviourMessage::eOnApplicationFocus, &focused );
        }

        mFocused = focused;
    }

    auto BehaviourEvents::DispatchHierarchy( scene::World &world ) -> void {
        auto listeners{ mSystem.GetListeners( BehaviourMessage::eOnTransformParentChanged ) };
        const auto childListeners{ mSystem.GetListeners( BehaviourMessage::eOnTransformChildrenChanged ) };
        listeners.insert( listeners.end(), childListeners.begin(), childListeners.end() );

        ankerl::unordered_dense::map<core::u64, Family> families{};
        families.reserve( listeners.size() );

        for ( const auto id: listeners ) {
            const auto *actor{ world.FindByID( id ) };

            if ( !actor || families.contains( id ) ) {
                continue;
            }

            const auto &relation{ actor->GetComponent<scene::RelationComponent>() };
            Family family{ .mParent = relation.GetParent().value_or( 0 ) };

            for ( const auto child: relation.GetChildren() ) {
                family.mChildren += ankerl::unordered_dense::hash<core::u64>{}( child );
            }

            families.emplace( id, family );
        }

        // The messages run scripts, which can change the hierarchy again: that is next frame's.
        const auto previous{ eastl::exchange( mFamilies, families ) };

        for ( const auto &[id, family]: families ) {
            const auto found{ previous.find( id ) };

            if ( found == previous.end() || found->second == family ) {
                continue;
            }

            if ( found->second.mParent != family.mParent ) {
                mSystem.SendTo( id, BehaviourMessage::eOnTransformParentChanged );
            }

            if ( found->second.mChildren != family.mChildren ) {
                mSystem.SendTo( id, BehaviourMessage::eOnTransformChildrenChanged );
            }
        }
    }

    auto BehaviourEvents::DispatchVisibility( scene::World &world ) -> void {
        auto listeners{ mSystem.GetListeners( BehaviourMessage::eOnBecameVisible ) };
        const auto hiddenListeners{ mSystem.GetListeners( BehaviourMessage::eOnBecameInvisible ) };
        listeners.insert( listeners.end(), hiddenListeners.begin(), hiddenListeners.end() );

        if ( listeners.empty() ) {
            mVisible.clear();
            return;
        }

        const bool hasView{ UpdateView( world ) };
        ActorSet visible{};

        for ( const auto id: listeners ) {
            if ( hasView && scene::IsInView( mView, scene::GetActorBounds( world, id ) ) ) {
                visible.insert( id );
            }
        }

        const auto previous{ eastl::exchange( mVisible, visible ) };

        for ( const auto id: visible ) {
            if ( !previous.contains( id ) ) {
                mSystem.SendTo( id, BehaviourMessage::eOnBecameVisible );
            }
        }

        for ( const auto id: previous ) {
            if ( !visible.contains( id ) ) {
                mSystem.SendTo( id, BehaviourMessage::eOnBecameInvisible );
            }
        }
    }

    auto BehaviourEvents::DispatchPointer( scene::World &world ) -> void {
        static constexpr BehaviourMessage kMessages[]{
            BehaviourMessage::eOnMouseEnter, BehaviourMessage::eOnMouseOver, BehaviourMessage::eOnMouseExit,
            BehaviourMessage::eOnMouseDown, BehaviourMessage::eOnMouseDrag, BehaviourMessage::eOnMouseUp,
        };

        if ( eastl::none_of( eastl::begin( kMessages ), eastl::end( kMessages ), [&]( const auto message ) { return mSystem.HasListeners( message ); } ) ) {
            mHovered = 0;
            mPressed = 0;
            return;
        }

        const auto hovered{ api::Input::GetIsPointerOver() ? FindUnderPointer( world ) : 0 };

        if ( hovered != mHovered ) {
            mSystem.SendTo( eastl::exchange( mHovered, hovered ), BehaviourMessage::eOnMouseExit );
            mSystem.SendTo( hovered, BehaviourMessage::eOnMouseEnter );
        }

        mSystem.SendTo( hovered, BehaviourMessage::eOnMouseOver );

        if ( hovered != 0 && api::Input::GetMouseButtonDown( api::MouseButton::eLeft ) ) {
            mPressed = hovered;
            mSystem.SendTo( mPressed, BehaviourMessage::eOnMouseDown );
        }

        if ( mPressed == 0 ) {
            return;
        }

        // Without the focus no button reads as held, so losing it also ends the press.
        if ( api::Input::GetMouseButton( api::MouseButton::eLeft ) ) {
            mSystem.SendTo( mPressed, BehaviourMessage::eOnMouseDrag );
        }
        else {
            mSystem.SendTo( eastl::exchange( mPressed, 0 ), BehaviourMessage::eOnMouseUp );
        }
    }

    auto BehaviourEvents::DispatchJointBreaks( scene::World &world ) -> void {
        auto *physics{ world.GetPhysics() };

        if ( !physics ) {
            return;
        }

        for ( const auto &joint: physics->TakeBrokenJoints() ) {
            mSystem.SendTo( joint.mActor, BehaviourMessage::eOnJointBreak, &joint.mForce );
        }
    }

    auto BehaviourEvents::DispatchBreakages( scene::World &world ) -> void {
        const auto *physics{ world.GetPhysics() };

        if ( !physics ) {
            return;
        }

        // Copied: what the scripts do may step physics on.
        const auto events{ physics->GetDestructionEvents() };

        for ( const auto &event: eastl::vector<physics::DestructionEvent>{ events.begin(), events.end() } ) {
            const core::float3 point{ event.mPoint };
            const abi::Breakage breakage{
                .mPoint = { point.x, point.y, point.z },
                .mNormal = { event.mNormal.x, event.mNormal.y, event.mNormal.z },
                .mEnergy = event.mEnergy,
                .mArea = event.mArea,
                .mLoosePieces = static_cast<core::f32>( event.mLoosePieces ),
            };
            mSystem.SendTo( event.mActor, BehaviourMessage::eOnBreak, &breakage );
        }
    }

    auto BehaviourEvents::DispatchPlayback( scene::World &world ) -> void {
        DispatchFinished( world, BehaviourMessage::eOnAudioFinished, mSounds, []( const scene::Actor &actor ) {
            const auto source{ actor.HasComponent<scene::AudioVoice>() ? actor.GetComponent<scene::AudioVoice>().GetSource() : nullptr };

            if ( !source ) {
                return Playback::eIdle;
            }

            return source->IsPlaying() || source->IsPaused() ? Playback::eActive : source->HasFinished() ? Playback::eFinished : Playback::eIdle;
        } );

        DispatchFinished( world, BehaviourMessage::eOnVideoFinished, mVideos, []( const scene::Actor &actor ) {
            const auto playback{ actor.HasComponent<scene::VideoScreen>() ? actor.GetComponent<scene::VideoScreen>().GetPlayback() : nullptr };

            switch ( playback ? playback->GetState() : mediaplayer::PlaybackState::eStopped ) {
                case mediaplayer::PlaybackState::ePlaying:
                case mediaplayer::PlaybackState::ePaused:
                    return Playback::eActive;
                case mediaplayer::PlaybackState::eEnded:
                    return Playback::eFinished;
                default:
                    return Playback::eIdle;
            }
        } );

        // Emitters count as stopped once their last particle is gone.
        DispatchFinished( world, BehaviourMessage::eOnParticleSystemStopped, mParticles, []( const scene::Actor &actor ) {
            if ( !actor.HasComponent<particles::ParticleSimulatorComponent>() ) {
                return Playback::eIdle;
            }

            const auto emitters{ actor.GetComponent<particles::ParticleSimulatorComponent>().GetInstances() };
            const bool active{ eastl::any_of( emitters.begin(), emitters.end(), []( const particles::ParticleEmitterInstance &emitter ) {
                return emitter.GetPlayback() != particles::ParticlePlayback::eStopped;
            } ) };

            return active ? Playback::eActive : Playback::eFinished;
        } );
    }

    auto BehaviourEvents::DispatchSequences( scene::World &world ) -> void {
        // The messages run scripts, which can stop sequences: collect first.
        eastl::vector<sequencer::SequenceMessage> events{};
        eastl::vector<core::u64> finished{};

        for ( const auto &[actor, player]: sequencer::SequencePlayers::Get( world ).mPlayers ) {
            if ( !player.mInstance || !player.mInstance->IsShown() ) {
                continue;
            }

            for ( const auto &message: player.mInstance->GetFrame().mMessages ) {
                events.push_back( { .mName = message.mName, .mActor = message.mActor != 0 ? message.mActor : actor } );
            }

            if ( player.mInstance->HasFinished() ) {
                finished.push_back( actor );
            }
        }

        for ( const auto &event: events ) {
            mSystem.SendTo( event.mActor, BehaviourMessage::eOnSequenceEvent, event.mName.c_str() );
        }

        for ( const auto actor: finished ) {
            mSystem.SendTo( actor, BehaviourMessage::eOnSequenceFinished, nullptr );
        }
    }

    auto BehaviourEvents::DispatchAnimation( scene::World &world ) -> void {
        const auto listening{ mSystem.GetListeners( BehaviourMessage::eOnAnimationEvent ) };

        if ( listening.empty() ) {
            return;
        }

        const ActorSet listeners{ listening.begin(), listening.end() };

        // The messages run scripts, which can add and remove actors: collect first.
        struct Call {
            core::u64 mActor{};
            core::u64 mAnimator{};
            animation::AnimationEvent mEvent{};
        };
        eastl::vector<Call> calls{};

        // The actor itself, or the nearest one above it that listens.
        const auto findListener{ [&]( const scene::TagComponent &tag ) {
            auto actor{ static_cast<core::u64>( tag.GetGuid() ) };

            while ( actor != 0 && !listeners.contains( actor ) ) {
                actor = world.GetHierarchyParent( actor );
            }

            return actor;
        } };

        for ( auto [handle, playback, tag]: world.GetRegistry().view<scene::SpritePlayback, scene::TagComponent>().each() ) {
            for ( auto &name: playback.TakeEvents() ) {
                if ( const auto actor{ findListener( tag ) }; actor != 0 ) {
                    calls.push_back( { .mActor = actor, .mEvent = { .mName = eastl::move( name ) } } );
                }
            }
        }

        for ( const auto [handle, component, tag]: world.GetRegistry().view<scene::AnimatorComponent, scene::TagComponent>().each() ) {
            auto *animator{ world.GetAnimation().Find( component.GetAnimatorID() ) };

            if ( !animator ) {
                continue;
            }

            const auto actor{ findListener( tag ) };

            for ( auto &event: animator->TakeEvents() ) {
                if ( actor != 0 ) {
                    calls.push_back( { .mActor = actor, .mAnimator = component.GetAnimatorID(), .mEvent = eastl::move( event ) } );
                }
            }
        }

        for ( const auto &call: calls ) {
            if ( auto *animator{ world.GetAnimation().Find( call.mAnimator ) } ) {
                animator->SetEventValue( call.mEvent.mValue );
            }

            mSystem.SendTo( call.mActor, BehaviourMessage::eOnAnimationEvent, call.mEvent.mName.c_str() );
        }
    }

    template<typename GetPlayback>
    auto BehaviourEvents::DispatchFinished( scene::World &world, const BehaviourMessage message, ActorSet &active, GetPlayback &&getPlayback ) -> void {
        ActorSet playing{};
        eastl::vector<core::u64> finished{};

        for ( const auto id: mSystem.GetListeners( message ) ) {
            const auto *actor{ world.FindByID( id ) };
            const auto playback{ actor ? getPlayback( *actor ) : Playback::eIdle };

            if ( playback == Playback::eActive ) {
                playing.insert( id );
            }
            else if ( playback == Playback::eFinished && active.contains( id ) ) {
                finished.push_back( id );
            }
        }

        active = eastl::move( playing );

        for ( const auto id: finished ) {
            mSystem.SendTo( id, message );
        }
    }

    auto BehaviourEvents::UpdateView( const scene::World &world ) -> bool {
        const auto *service{ ScriptingService::GetPtr() };
        return service && scene::UpdateGameView( world, service->GetViewSize(), mView );
    }

    auto BehaviourEvents::FindUnderPointer( scene::World &world ) -> core::u64 {
        auto *physics{ world.GetPhysics() };

        if ( !physics || !UpdateView( world ) ) {
            return 0;
        }

        // The view's near and far points under the pointer, back from clip space.
        const auto pointer{ api::Input::GetMouseViewportPosition() };
        const auto inverse{ glm::inverse( mView.GetViewProjection() ) };
        const auto unproject = [&]( const core::f32 depth ) -> core::double3 {
            const auto point{ inverse * core::float4{ pointer.x * 2.0f - 1.0f, 1.0f - pointer.y * 2.0f, depth, 1.0f } };
            return world.GetOrigin() + core::double3{ core::float3{ point } / point.w };
        };

        const auto first{ unproject( 0.0f ) };
        const core::float3 span{ unproject( 1.0f ) - first };

        // Colliders on the layers scripts' own raycasts look at.
        const physics::PhysicsQueryFilter filter{
            .mAccept = []( const void *context, const core::u64 id ) {
                const auto *actor{ static_cast<const scene::World *>( context )->FindByID( id ) };
                return actor && ( scene::kDefaultRaycastLayers & ( 1u << actor->GetComponent<scene::TagComponent>().GetLayer() ) ) != 0;
            },
            .mAcceptContext = &world,
        };

        if ( world.GetPhysicsSettings().mDimension == physics::PhysicsDimension::e3D ) {
            const auto hit{ physics->GetWorld().CastRay( { .mOrigin = first, .mDirection = span }, filter ) };
            return hit.mHit ? hit.mUserData : 0;
        }

        if ( glm::abs( span.z ) < kMinPlaneSlope ) {
            return 0;
        }

        eastl::vector<core::u64> touched{};
        const auto point{ first - core::double3{ span } * ( first.z / static_cast<core::f64>( span.z ) ) };
        physics->GetWorld().OverlapSphere( point, kPointerRadius2D, filter, touched );
        return touched.empty() ? 0 : touched.front();
    }

}// namespace mikoto::scripting
