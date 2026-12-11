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

#include <Physics/Sources/PhysicsWorldInternal.hh>

namespace mikoto::physics {

    using namespace mikoto::core;
    using namespace mikoto::scene;

    // Distance a rigid character may hover above the ground and still count as standing on it.
    static constexpr core::f32 kCharacterMaxSeparation{ 0.05f };

    auto PhysicsWorld::RemoveCharacter( entt::entity entity ) -> void {
        const auto found{ mCharacters.find( entity ) };

        if ( found == mCharacters.end() ) {
            return;
        }

        if ( found->second.mRigid ) {
            found->second.mRigid->RemoveFromPhysicsSystem();
        }

        if ( found->second.mVirtual ) {
            mSimulationInfo->mContactListener.UpdateCharacterContacts( found->second.mContacts, {} );
            mCharacterCollisions.Remove( found->second.mVirtual );
        }

        mCharacters.erase( found );
    }

    auto PhysicsWorld::SynchronizeCharacters() -> void {
        auto &registry{ mScene->GetRegistry() };
        eastl::vector<entt::entity> removed{};

        for ( const auto &[entity, state]: mCharacters ) {
            if ( !registry.valid( entity ) || !registry.all_of<scene::CharacterControllerComponent, scene::TransformComponent>( entity ) || !registry.get<scene::CharacterControllerComponent>( entity ).IsEnabled() ) {
                removed.push_back( entity );
            }
        }

        for ( auto entity: removed ) {
            RemoveCharacter( entity );
        }

        for ( auto [entity, component, transform, tag]: registry.view<scene::CharacterControllerComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !component.IsEnabled() ) {
                continue;
            }

            const auto &world{ transform.GetWorldTransform() };
            const core::float3 position{ world[3] };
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
                state.mPreviousPose = state.mSimulatedPose = BodyPose{ position, rotation };

                try {
                    if ( component.GetRadius() <= 0 || component.GetHalfHeight() <= 0 || component.GetMaxSlopeAngle() < 0 || component.GetMaxSlopeAngle() >= .5f * JPH::JPH_PI || component.GetMaxStepHeight() < 0 || component.GetMaxStrength() < 0 || component.GetGravityFactor() < 0 ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid character capsule or movement settings." );
                    }

                    for ( int i{}; i < 3; ++i ) {
                        if ( glm::abs( glm::length( core::float3{ world[i] } ) - 1 ) > .001f ) {
                            MKT_THROW_RUNTIME_ERROR( "Characters require unit world scale; scale their visual children." );
                        }
                    }

                    // CharacterBaseTest places the entity origin at the capsule's feet.
                    JPH::RefConst<JPH::Shape> capsule{ new JPH::CapsuleShape{ component.GetHalfHeight(), component.GetRadius() } };
                    const auto shape{ JPH::RotatedTranslatedShapeSettings{ { 0, component.GetHalfHeight() + component.GetRadius(), 0 }, JPH::Quat::sIdentity(), capsule }.Create() };

                    if ( shape.HasError() ) {
                        MKT_THROW_RUNTIME_ERROR( shape.GetError().c_str() );
                    }

                    if ( component.GetControllerType() == scene::CharacterControllerType::eVirtual ) {
                        JPH::CharacterVirtualSettings settings{};
                        settings.mShape = shape.Get();
                        settings.mMaxSlopeAngle = component.GetMaxSlopeAngle();
                        settings.mMaxStrength = component.GetMaxStrength();
                        settings.mSupportingVolume = JPH::Plane{ JPH::Vec3::sAxisY(), -component.GetRadius() };
                        state.mVirtual = new JPH::CharacterVirtual{ &settings, GetFloat3F( position ), GetQuatF( rotation ), tag.GetGuid(), &mSimulationInfo->mPhysicsSystem };
                        state.mVirtual->SetCharacterVsCharacterCollision( &mCharacterCollisions );
                        mCharacterCollisions.Add( state.mVirtual );
                    }
                    else {
                        JPH::CharacterSettings settings{};
                        settings.mShape = shape.Get();
                        settings.mMaxSlopeAngle = component.GetMaxSlopeAngle();
                        settings.mLayer = kMovingLayer;
                        settings.mGravityFactor = component.GetGravityFactor();
                        settings.mFriction = .5f;
                        settings.mSupportingVolume = JPH::Plane{ JPH::Vec3::sAxisY(), -component.GetRadius() };
                        state.mRigid = new JPH::Character{ &settings, GetFloat3F( position ), GetQuatF( rotation ), tag.GetGuid(), &mSimulationInfo->mPhysicsSystem };
                        state.mRigid->AddToPhysicsSystem( JPH::EActivation::Activate );
                    }
                } catch ( const std::exception &error ) {
                    state.mError = error.what();
                    MKT_CORE_LOGGER_WARN( "Character disabled: {}", error.what() );
                }

                it = mCharacters.emplace( entity, eastl::move( state ) ).first;
            }

            auto &state{ it->second };

            if ( glm::length2( state.mPosition - position ) > .000001f || glm::abs( glm::dot( state.mRotation, rotation ) ) < .99999f ) {
                if ( state.mRigid ) {
                    state.mRigid->SetPositionAndRotation( GetFloat3F( position ), GetQuatF( rotation ) );
                }

                if ( state.mVirtual ) {
                    state.mVirtual->SetPosition( GetFloat3F( position ) );
                    state.mVirtual->SetRotation( GetQuatF( rotation ) );
                }

                state.mPosition = position;
                state.mRotation = rotation;

                // A moved character restarts from its new pose instead of blending from the old one.
                state.mPreviousPose = state.mSimulatedPose = BodyPose{ position, rotation };
            }
        }
    }

    auto PhysicsWorld::UpdateCharacters( core::f32 dt ) -> void {
        auto &registry{ mScene->GetRegistry() };

        for ( auto &[entity, state]: mCharacters ) {
            auto &component{ registry.get<scene::CharacterControllerComponent>( entity ) };

            if ( state.mVirtual ) {
                // CharacterVirtualTest::HandleInput: inherit ground motion before jump and gravity.
                auto &character{ *state.mVirtual };
                character.UpdateGroundVelocity();
                const auto up{ character.GetUp() };
                const auto vertical{ character.GetLinearVelocity().Dot( up ) * up };
                const auto ground{ character.GetGroundVelocity() };
                JPH::Vec3 velocity{ vertical };

                if ( character.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround && ( vertical - ground ).Dot( up ) < .1f ) {
                    velocity = ground;
                    velocity += up * glm::max( 0.0f, component.mJumpSpeed );
                }

                const auto desired{ GetFloat3F( component.mDesiredVelocity ) };
                velocity += desired - up * desired.Dot( up ) + mSimulationInfo->mPhysicsSystem.GetGravity() * component.GetGravityFactor() * dt;
                character.SetLinearVelocity( velocity );
                JPH::CharacterVirtual::ExtendedUpdateSettings settings{};
                settings.mWalkStairsStepUp = up * component.GetMaxStepHeight();

                if ( !component.DoesStickToFloor() ) {
                    settings.mStickToFloorStepDown = JPH::Vec3::sZero();
                }

                auto &system{ mSimulationInfo->mPhysicsSystem };
                character.ExtendedUpdate( dt, system.GetGravity() * component.GetGravityFactor(), settings,
                    system.GetDefaultBroadPhaseLayerFilter( kMovingLayer ), system.GetDefaultLayerFilter( kMovingLayer ), {}, {}, *mSimulationInfo->mTempAllocator );

                // Virtual characters do not own a body in Jolt's rigid-body solver.
                // Their contact snapshot includes cached user IDs, including sensors;
                // never dereference the possibly stale mCharacterB pointer.
                eastl::vector<ContactEvent> contacts{};
                for ( const auto &contact: character.GetActiveContacts() ) {
                    if ( !contact.mUserData || ( contact.mIsSensorB ? contact.mDistance > 0 : !contact.mHadCollision ) ) {
                        continue;
                    }
                    const auto found{ eastl::find_if( contacts.begin(), contacts.end(), [&]( const ContactEvent &event ) {
                        return event.mEntityB == contact.mUserData && event.mIsTrigger == contact.mIsSensorB;
                    } ) };
                    if ( found == contacts.end() ) {
                        contacts.push_back( { ContactEvent::Type::eEnter, character.GetUserData(), contact.mUserData, contact.mIsSensorB } );
                    }
                }
                mSimulationInfo->mContactListener.UpdateCharacterContacts( state.mContacts, contacts );
                state.mContacts = eastl::move( contacts );
            }
            else if ( state.mRigid ) {
                // CharacterTest::HandleInput: project motion away from unwalkable surfaces.
                auto &character{ *state.mRigid };
                auto desired{ GetFloat3F( component.mDesiredVelocity ) };
                desired.SetY( 0 );

                if ( character.GetGroundState() == JPH::CharacterBase::EGroundState::OnSteepGround || character.GetGroundState() == JPH::CharacterBase::EGroundState::NotSupported ) {
                    auto normal{ character.GetGroundNormal() };
                    normal.SetY( 0 );
                    const float dot{ normal.Dot( desired ) };

                    if ( dot < 0 && normal.LengthSq() > .0001f ) {
                        desired -= dot * normal / normal.LengthSq();
                    }
                }

                desired.SetY( character.GetLinearVelocity().GetY() );
                auto velocity{ .75f * character.GetLinearVelocity() + .25f * desired };

                if ( character.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround ) {
                    velocity += JPH::Vec3::sAxisY() * glm::max( 0.0f, component.mJumpSpeed );
                }

                character.SetLinearVelocity( velocity );
            }

            component.mJumpSpeed = 0;
        }
    }

    // Per step: record the character's pose and ground state. Present writes the scene,
    // blended between the last two steps like rigid bodies.
    auto PhysicsWorld::PostUpdateCharacters() -> void {
        for ( auto &[entity, state]: mCharacters ) {
            const JPH::CharacterBase *character{};

            if ( state.mRigid ) {
                state.mRigid->PostSimulation( kCharacterMaxSeparation );
                character = state.mRigid.GetPtr();
            }
            else if ( state.mVirtual ) {
                character = state.mVirtual.GetPtr();
            }
            else {
                continue;
            }

            const BodyPose pose{ GetFloat3F( state.mRigid ? state.mRigid->GetPosition() : state.mVirtual->GetPosition() ),
                GetQuatF( state.mRigid ? state.mRigid->GetRotation() : state.mVirtual->GetRotation() ) };

            state.mPreviousPose = state.mSimulatedPose;
            state.mSimulatedPose = pose;
            mScene->GetRegistry().get<scene::CharacterControllerComponent>( entity ).mGrounded = character->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
        }
    }
}// namespace mikoto::physics
