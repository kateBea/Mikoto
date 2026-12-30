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

#include <EASTL/algorithm.h>

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Physics/Jolt/JoltPhysicsWorldInternal.hh>

namespace mikoto::physics::jolt {

    using namespace mikoto::core;

    // Distance a rigid character may hover above the ground and still count as standing on it.
    static constexpr core::f32 kCharacterMaxSeparation{ 0.05f };

    // Friction of a rigid character's capsule against the ground.
    static constexpr core::f32 kRigidCharacterFriction{ 0.5f };

    // Slopes must stay below vertical: Jolt measures the walkable angle from the up axis.
    static constexpr core::f32 kMaxWalkableSlope{ 0.5f * JPH::JPH_PI };

    JoltCharacterSimulation::JoltCharacterSimulation( JoltPhysicsWorld &world )
        : mWorld{ world } {
    }

    JoltCharacterSimulation::~JoltCharacterSimulation() {
        while ( !mCharacters.empty() ) {
            DestroyCharacter( PhysicsCharacterID{ mCharacters.begin()->first } );
        }
    }

    auto JoltCharacterSimulation::CreateCharacter( const PhysicsCharacterDescription &description, eastl::string &error ) -> PhysicsCharacterID {
        MKT_BEGIN_PROFILER();
        error.clear();

        const auto &component{ *description.mSettings };
        CharacterRecord record{};

        try {
            if ( component.GetRadius() <= 0 || component.GetHalfHeight() <= 0 || component.GetMaxSlopeAngle() < 0 || component.GetMaxSlopeAngle() >= kMaxWalkableSlope ||
                 component.GetMaxStepHeight() < 0 || component.GetMaxStrength() < 0 || component.GetGravityFactor() < 0 ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid character capsule or movement settings." );
            }

            // CharacterBaseTest places the entity origin at the capsule's feet.
            JPH::RefConst<JPH::Shape> capsule{ new JPH::CapsuleShape{ component.GetHalfHeight(), component.GetRadius() } };
            const auto shape{ JPH::RotatedTranslatedShapeSettings{ { 0, component.GetHalfHeight() + component.GetRadius(), 0 }, JPH::Quat::sIdentity(), capsule }.Create() };

            if ( shape.HasError() ) {
                MKT_THROW_RUNTIME_ERROR( shape.GetError().c_str() );
            }

            const auto position{ ToJolt( description.mPose.mPosition ) };
            const auto rotation{ ToJolt( description.mPose.mRotation ) };
            auto &system{ mWorld.GetSystem() };

            if ( component.GetControllerType() == scene::CharacterControllerType::eVirtual ) {
                JPH::CharacterVirtualSettings settings{};
                settings.mShape = shape.Get();
                settings.mMaxSlopeAngle = component.GetMaxSlopeAngle();
                settings.mMaxStrength = component.GetMaxStrength();
                settings.mSupportingVolume = JPH::Plane{ JPH::Vec3::sAxisY(), -component.GetRadius() };
                record.mVirtual = new JPH::CharacterVirtual{ &settings, position, rotation, description.mUserData, &system };
                record.mVirtual->SetCharacterVsCharacterCollision( &mCollisions );
                mCollisions.Add( record.mVirtual );
            }
            else {
                JPH::CharacterSettings settings{};
                settings.mShape = shape.Get();
                settings.mMaxSlopeAngle = component.GetMaxSlopeAngle();
                settings.mLayer = ToObjectLayer( CollisionLayer::eCharacter, description.mLayer );
                settings.mGravityFactor = component.GetGravityFactor();
                settings.mFriction = kRigidCharacterFriction;
                settings.mSupportingVolume = JPH::Plane{ JPH::Vec3::sAxisY(), -component.GetRadius() };
                record.mRigid = new JPH::Character{ &settings, position, rotation, description.mUserData, &system };
                record.mRigid->AddToPhysicsSystem( JPH::EActivation::Activate );
            }
        } catch ( const std::exception &exception ) {
            error = exception.what();
            return {};
        }

        const PhysicsCharacterID id{ mNextID++ };
        mCharacters.emplace( id.mValue, eastl::move( record ) );

        return id;
    }

    auto JoltCharacterSimulation::DestroyCharacter( const PhysicsCharacterID character ) -> void {
        const auto found{ mCharacters.find( character.mValue ) };

        if ( found == mCharacters.end() ) {
            return;
        }

        if ( found->second.mRigid ) {
            found->second.mRigid->RemoveFromPhysicsSystem();
        }

        if ( found->second.mVirtual ) {
            mWorld.GetContactListener().UpdateCharacterContacts( found->second.mContacts, {} );
            mCollisions.Remove( found->second.mVirtual );
        }

        mCharacters.erase( found );
    }

    auto JoltCharacterSimulation::SetCharacterPose( const PhysicsCharacterID character, const PhysicsPose &pose ) -> void {
        const auto found{ mCharacters.find( character.mValue ) };

        if ( found == mCharacters.end() ) {
            return;
        }

        if ( found->second.mRigid ) {
            found->second.mRigid->SetPositionAndRotation( ToJolt( pose.mPosition ), ToJolt( pose.mRotation ) );
        }

        if ( found->second.mVirtual ) {
            found->second.mVirtual->SetPosition( ToJolt( pose.mPosition ) );
            found->second.mVirtual->SetRotation( ToJolt( pose.mRotation ) );
        }
    }

    auto JoltCharacterSimulation::SetCharacterRotation( const PhysicsCharacterID character, const core::quat &rotation ) -> void {
        const auto found{ mCharacters.find( character.mValue ) };

        if ( found == mCharacters.end() ) {
            return;
        }

        if ( found->second.mRigid ) {
            found->second.mRigid->SetRotation( ToJolt( rotation ) );
        }

        if ( found->second.mVirtual ) {
            found->second.mVirtual->SetRotation( ToJolt( rotation ) );
        }
    }

    auto JoltCharacterSimulation::SetCharacterState( const PhysicsCharacterID character, const PhysicsCharacterState &state ) -> void {
        const auto found{ mCharacters.find( character.mValue ) };

        if ( found == mCharacters.end() ) {
            return;
        }

        SetCharacterPose( character, state.mPose );

        if ( found->second.mRigid ) {
            found->second.mRigid->SetLinearVelocity( ToJolt( state.mVelocity ) );
        }

        if ( auto &controller{ found->second.mVirtual } ) {
            controller->SetLinearVelocity( ToJolt( state.mVelocity ) );

            // What it stands on there decides about its next move.
            auto &system{ mWorld.GetSystem() };
            const auto layer{ ToObjectLayer( CollisionLayer::eCharacter, found->second.mLayer ) };
            controller->RefreshContacts( system.GetDefaultBroadPhaseLayerFilter( layer ), system.GetDefaultLayerFilter( layer ), {}, {}, mWorld.GetTempAllocator() );
        }
    }

    auto JoltCharacterSimulation::MoveCharacter( const PhysicsCharacterID character, const scene::CharacterControllerComponent &component,
        const PhysicsCharacterMove &move, const core::f32 dt ) -> void {
        const auto found{ mCharacters.find( character.mValue ) };

        if ( found == mCharacters.end() ) {
            return;
        }

        auto &record{ found->second };
        auto &system{ mWorld.GetSystem() };
        record.mLayer = move.mLayer;
        const auto layer{ ToObjectLayer( CollisionLayer::eCharacter, move.mLayer ) };

        if ( record.mVirtual ) {
            // CharacterVirtualTest::HandleInput: inherit ground motion before jump and gravity.
            auto &controller{ *record.mVirtual };
            controller.UpdateGroundVelocity();
            const auto up{ controller.GetUp() };
            const auto vertical{ controller.GetLinearVelocity().Dot( up ) * up };
            const auto ground{ controller.GetGroundVelocity() };
            JPH::Vec3 velocity{ vertical };

            if ( controller.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround && ( vertical - ground ).Dot( up ) < .1f ) {
                velocity = ground;
                velocity += up * move.mJump;
            }

            const auto desired{ ToJolt( move.mVelocity ) };
            velocity += desired - up * desired.Dot( up ) + system.GetGravity() * component.GetGravityFactor() * dt;
            controller.SetLinearVelocity( velocity );

            JPH::CharacterVirtual::ExtendedUpdateSettings settings{};
            settings.mWalkStairsStepUp = up * component.GetMaxStepHeight();

            if ( !component.DoesStickToFloor() ) {
                settings.mStickToFloorStepDown = JPH::Vec3::sZero();
            }

            controller.ExtendedUpdate( dt, system.GetGravity() * component.GetGravityFactor(), settings,
                system.GetDefaultBroadPhaseLayerFilter( layer ), system.GetDefaultLayerFilter( layer ), {}, {}, mWorld.GetTempAllocator() );

            if ( const auto carrier{ controller.GetGroundBodyID() }; !carrier.IsInvalid() && system.GetBodyInterface().GetMotionType( carrier ) == JPH::EMotionType::Dynamic ) {
                mWorld.GetContactListener().AddCarrier( carrier );
            }

            // Virtual characters own no body in the rigid-body solver. Their contact snapshot
            // includes cached user data, including sensors; never dereference mCharacterB.
            eastl::vector<ContactEvent> contacts{};

            for ( const auto &contact: controller.GetActiveContacts() ) {
                if ( !contact.mUserData || ( contact.mIsSensorB ? contact.mDistance > 0 : !contact.mHadCollision ) ) {
                    continue;
                }

                const auto known{ eastl::find_if( contacts.begin(), contacts.end(), [&]( const ContactEvent &event ) {
                    return event.mEntityB == contact.mUserData && event.mIsTrigger == contact.mIsSensorB;
                } ) };

                if ( known == contacts.end() ) {
                    contacts.push_back( {
                        .mType = ContactEvent::Type::eEnter,
                        .mEntityA = controller.GetUserData(),
                        .mEntityB = contact.mUserData,
                        .mIsTrigger = contact.mIsSensorB,
                        .mPoint = core::double3{ contact.mPosition.GetX(), contact.mPosition.GetY(), contact.mPosition.GetZ() },
                        // Jolt's points toward the character.
                        .mNormal = -ToFloat3( contact.mContactNormal ),
                        .mRelativeVelocity = ToFloat3( contact.mLinearVelocity - controller.GetLinearVelocity() ),
                    } );
                }
            }

            mWorld.GetContactListener().UpdateCharacterContacts( record.mContacts, contacts );
            record.mContacts = eastl::move( contacts );
        }
        else if ( record.mRigid ) {
            // CharacterTest::HandleInput: project motion away from unwalkable surfaces.
            auto &controller{ *record.mRigid };
            controller.SetLayer( layer );
            auto desired{ ToJolt( move.mVelocity ) };
            desired.SetY( 0 );

            if ( controller.GetGroundState() == JPH::CharacterBase::EGroundState::OnSteepGround ||
                 controller.GetGroundState() == JPH::CharacterBase::EGroundState::NotSupported ) {
                auto normal{ controller.GetGroundNormal() };
                normal.SetY( 0 );
                const float dot{ normal.Dot( desired ) };

                if ( dot < 0 && normal.LengthSq() > .0001f ) {
                    desired -= dot * normal / normal.LengthSq();
                }
            }

            desired.SetY( controller.GetLinearVelocity().GetY() );
            auto velocity{ .75f * controller.GetLinearVelocity() + .25f * desired };

            if ( controller.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround ) {
                velocity += JPH::Vec3::sAxisY() * move.mJump;
            }

            controller.SetLinearVelocity( velocity );
        }
    }

    auto JoltCharacterSimulation::FinishStep() -> void {
        for ( auto &[id, record]: mCharacters ) {
            if ( record.mRigid ) {
                record.mRigid->PostSimulation( kCharacterMaxSeparation );
            }
        }
    }

    auto JoltCharacterSimulation::ReadCharacter( const PhysicsCharacterID character ) const -> PhysicsCharacterState {
        const auto found{ mCharacters.find( character.mValue ) };

        if ( found == mCharacters.end() ) {
            return {};
        }

        const auto &record{ found->second };
        const JPH::CharacterBase *controller{ record.mRigid ? static_cast<const JPH::CharacterBase *>( record.mRigid.GetPtr() ) : record.mVirtual.GetPtr() };

        if ( !controller ) {
            return {};
        }

        const auto pose{ record.mRigid ? ToPose( record.mRigid->GetPosition(), record.mRigid->GetRotation() )
                                       : ToPose( record.mVirtual->GetPosition(), record.mVirtual->GetRotation() ) };

        return PhysicsCharacterState{
            .mPose = pose,
            .mVelocity = ToFloat3( record.mRigid ? record.mRigid->GetLinearVelocity() : record.mVirtual->GetLinearVelocity() ),
            .mGrounded = controller->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround,
        };
    }
}// namespace mikoto::physics::jolt
