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

#include <Physics/PhysicsSceneBridgeInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // Characters need unit world scale ( within this tolerance per axis ); scale their visual children.
    static constexpr core::f32 kUnitScaleTolerance{ 0.001f };

    auto PhysicsSceneBridge::RemoveCharacter( const entt::entity entity ) -> void {
        const auto found{ mCharacters.find( entity ) };

        if ( found == mCharacters.end() ) {
            return;
        }

        if ( found->second.mCharacter.IsValid() && mCharacterSimulation ) {
            mCharacterSimulation->DestroyCharacter( found->second.mCharacter );
        }

        mCharacters.erase( found );
    }

    auto PhysicsSceneBridge::SynchronizeCharacters() -> void {
        auto &registry{ mScene.GetRegistry() };
        eastl::vector<entt::entity> removed{};
        const bool supported{ registry.view<scene::CharacterControllerComponent>().empty() ||
                              ( CheckSupported<scene::CharacterControllerComponent>( "CharacterControllerComponent" ) && mCharacterSimulation ) };

        for ( const auto &[entity, state]: mCharacters ) {
            if ( !supported || !registry.valid( entity ) || !registry.all_of<scene::CharacterControllerComponent, scene::TransformComponent>( entity ) ||
                 !registry.get<scene::CharacterControllerComponent>( entity ).IsEnabled() ) {
                removed.push_back( entity );
            }
        }

        for ( const auto entity: removed ) {
            RemoveCharacter( entity );
        }

        if ( !supported || !mCharacterSimulation ) {
            return;
        }

        for ( auto [entity, component, transform, tag]: registry.view<scene::CharacterControllerComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !component.IsEnabled() ) {
                continue;
            }

            const auto &world{ transform.GetWorldTransform() };
            const auto position{ transform.GetWorldPosition() };
            const core::quat rotation{ glm::normalize( glm::quat_cast( world ) ) };
            auto it{ mCharacters.find( entity ) };

            if ( it != mCharacters.end() && it->second.mRevision != component.GetRevision() ) {
                RemoveCharacter( entity );
                it = mCharacters.end();
            }

            if ( it == mCharacters.end() ) {
                CharacterState state{};
                state.mRevision = component.GetRevision();
                state.mPosition = position;
                state.mRotation = rotation;
                state.mPreviousPose = state.mSimulatedPose = PhysicsPose{ position, rotation };
                state.mSceneRevision = transform.GetWorldRevision();
                state.mScenePosition = position;

                bool unitScale{ true };

                for ( core::i32 axis{}; axis < 3; ++axis ) {
                    unitScale &= glm::abs( glm::length( core::float3{ world[axis] } ) - 1.0f ) <= kUnitScaleTolerance;
                }

                if ( !unitScale ) {
                    state.mError = "Characters require unit world scale; scale their visual children.";
                }
                else {
                    state.mCharacter = mCharacterSimulation->CreateCharacter(
                        PhysicsCharacterDescription{ .mSettings = &component, .mPose = { position, rotation }, .mUserData = tag.GetGuid(), .mLayer = tag.GetLayer() }, state.mError );
                }

                if ( !state.mCharacter.IsValid() ) {
                    MKT_CORE_LOGGER_WARN( "Character disabled: {}", state.mError.c_str() );
                }

                it = mCharacters.emplace( entity, eastl::move( state ) ).first;
            }

            ApplyCharacterSceneEdit( it->second, transform );
        }
    }

    // Physics owns a character's pose; an edit made by anything else is applied by kind.
    // A new position is a teleport: the character restarts there with no blend. A new
    // rotation alone turns it in place and keeps the simulated position. The scene holds
    // the blended pose, which trails the simulation, so treating a scripted turn as a
    // teleport dropped the last step every frame and left a turning character in place.
    auto PhysicsSceneBridge::ApplyCharacterSceneEdit( CharacterState &state, const scene::TransformComponent &transform ) -> void {
        if ( transform.GetWorldRevision() == state.mSceneRevision ) {
            return;
        }

        const auto position{ transform.GetWorldPosition() };
        const core::quat rotation{ glm::normalize( glm::quat_cast( transform.GetWorldTransform() ) ) };
        const bool isPlaced{ position != state.mScenePosition };

        state.mSceneRevision = transform.GetWorldRevision();
        state.mScenePosition = position;

        if ( !state.mCharacter.IsValid() ) {
            return;
        }

        if ( isPlaced ) {
            mCharacterSimulation->SetCharacterPose( state.mCharacter, PhysicsPose{ position, rotation } );
            state.mPosition = position;
            state.mRotation = rotation;
            state.mPreviousPose = state.mSimulatedPose = PhysicsPose{ position, rotation };
            return;
        }

        mCharacterSimulation->SetCharacterRotation( state.mCharacter, rotation );
        state.mRotation = rotation;
        state.mPreviousPose.mRotation = rotation;
        state.mSimulatedPose.mRotation = rotation;
    }

    // Scripts place and turn characters in the fixed update too, right before a step. Left for the
    // next Synchronize, that would be lost: Present writes the simulated pose over it first.
    auto PhysicsSceneBridge::ApplyCharacterSceneEdits() -> void {
        if ( mCharacters.empty() ) {
            return;
        }

        mScene.UpdateWorldTransformations();
        const auto &registry{ mScene.GetRegistry() };

        for ( auto &[entity, state]: mCharacters ) {
            const auto *transform{ registry.valid( entity ) ? registry.try_get<scene::TransformComponent>( entity ) : nullptr };

            if ( transform ) {
                ApplyCharacterSceneEdit( state, *transform );
            }
        }
    }

    // After Present writes character poses and the scene recomputes world transforms:
    // remember what physics left, so only later edits by others count as edits.
    auto PhysicsSceneBridge::RecordCharacterScenePoses( eastl::span<const entt::entity> entities ) -> void {
        auto &registry{ mScene.GetRegistry() };

        for ( const auto entity: entities ) {
            const auto found{ mCharacters.find( entity ) };

            if ( found == mCharacters.end() ) {
                continue;
            }

            const auto &transform{ registry.get<scene::TransformComponent>( entity ) };
            found->second.mSceneRevision = transform.GetWorldRevision();
            found->second.mScenePosition = transform.GetWorldPosition();
        }
    }

    auto PhysicsSceneBridge::MoveCharacters( const core::f32 step ) -> void {
        if ( !mCharacterSimulation ) {
            return;
        }

        for ( auto &[entity, state]: mCharacters ) {
            MoveCharacter( entity, state, step );
        }
    }

    auto PhysicsSceneBridge::MoveCharacter( const entt::entity entity, CharacterState &state, const core::f32 step ) -> void {
        if ( !state.mCharacter.IsValid() ) {
            return;
        }

        auto &registry{ mScene.GetRegistry() };
        auto &component{ registry.get<scene::CharacterControllerComponent>( entity ) };

        // A jump is applied by the first step after the request, or dropped if that step
        // finds the character off the ground.
        const PhysicsCharacterMove move{
            .mVelocity = component.GetMoveVelocity(),
            .mJump = component.ConsumeJump(),
            .mLayer = registry.get<scene::TagComponent>( entity ).GetLayer(),
        };
        mCharacterSimulation->MoveCharacter( state.mCharacter, component, move, step );
    }

    // Per step: record the character's pose and ground state. Present writes the scene,
    // blended between the last two steps like rigid bodies.
    auto PhysicsSceneBridge::ReadCharacters() -> void {
        if ( !mCharacterSimulation ) {
            return;
        }

        for ( auto &[entity, state]: mCharacters ) {
            ReadCharacter( entity, state );
        }
    }

    auto PhysicsSceneBridge::ReadCharacter( const entt::entity entity, CharacterState &state ) -> void {
        if ( !state.mCharacter.IsValid() ) {
            return;
        }

        const auto character{ mCharacterSimulation->ReadCharacter( state.mCharacter ) };
        state.mPreviousPose = state.mSimulatedPose;
        state.mSimulatedPose = character.mPose;
        mScene.GetRegistry().get<scene::CharacterControllerComponent>( entity ).SetGrounded( character.mGrounded );
    }

    auto PhysicsSceneBridge::SetCharacterState( const entt::entity entity, const PhysicsCharacterState &state ) -> void {
        const auto found{ mCharacters.find( entity ) };

        if ( found == mCharacters.end() || !found->second.mCharacter.IsValid() ) {
            return;
        }

        FinishStep();
        mCharacterSimulation->SetCharacterState( found->second.mCharacter, state );
        found->second.mPreviousPose = state.mPose;
        found->second.mSimulatedPose = state.mPose;
        mScene.GetRegistry().get<scene::CharacterControllerComponent>( entity ).SetGrounded( state.mGrounded );
    }

    auto PhysicsSceneBridge::StepCharacter( const entt::entity entity, const core::f32 step ) -> void {
        if ( const auto found{ mCharacters.find( entity ) }; found != mCharacters.end() ) {
            FinishStep();
            ApplyCharacterSceneEdits();
            MoveCharacter( entity, found->second, step );
            ReadCharacter( entity, found->second );
        }
    }

    auto PhysicsSceneBridge::SetCharacterOffset( const entt::entity entity, const core::float3 &offset, const core::f32 seconds ) -> void {
        if ( const auto found{ mCharacters.find( entity ) }; found != mCharacters.end() ) {
            found->second.mOffset = offset;
            found->second.mOffsetSeconds = seconds;
            found->second.mOffsetLeft = seconds;
        }
    }

    auto PhysicsSceneBridge::ReadCharacterState( const entt::entity entity ) const -> eastl::optional<PhysicsCharacterState> {
        const auto found{ mCharacters.find( entity ) };

        if ( found == mCharacters.end() || !found->second.mCharacter.IsValid() ) {
            return eastl::nullopt;
        }

        return mCharacterSimulation->ReadCharacter( found->second.mCharacter );
    }

    auto PhysicsSceneBridge::FindSimulatedPose( const entt::entity entity ) const -> eastl::optional<PhysicsPose> {
        if ( const auto found{ mCharacters.find( entity ) }; found != mCharacters.end() && found->second.mCharacter.IsValid() ) {
            return found->second.mSimulatedPose;
        }

        // Kinematic ones are where the scene puts them.
        const auto found{ mEntityBodies.find( entity ) };
        const auto *body{ mScene.GetRegistry().try_get<scene::RigidBodyComponent>( entity ) };

        if ( found == mEntityBodies.end() || !found->second.mActor.IsValid() || !body || body->GetBodyType() != scene::RigidBodyComponent::BodyType::eDynamic ) {
            return eastl::nullopt;
        }

        return found->second.mSimulatedPose;
    }
}// namespace mikoto::physics
