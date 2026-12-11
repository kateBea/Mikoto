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

    auto PhysicsWorld::RemoveVehicle( entt::entity entity ) -> void {
        const auto it{ mVehicles.find( entity ) };

        if ( it == mVehicles.end() ) {
            return;
        }

        // Both registrations retain access to the chassis. Detach before any
        // collider replacement, scene teardown, or rigid-body destruction.
        auto *constraint{ it->second.mConstraint.GetPtr() };

        if ( constraint ) {
            mSimulationInfo->mPhysicsSystem.RemoveStepListener( constraint );
            mSimulationInfo->mPhysicsSystem.RemoveConstraint( constraint );
        }

        for ( auto &wheel: it->second.mWheelConstraints ) {
            mSimulationInfo->mPhysicsSystem.RemoveConstraint( wheel );
        }

        for ( auto wheel: it->second.mWheelBodies ) {
            mSimulationInfo->mBodyInterface->RemoveBody( wheel );
            mSimulationInfo->mBodyInterface->DestroyBody( wheel );
        }

        it->second.mChassis->SetCollisionGroup( it->second.mOriginalCollisionGroup );
        mVehicles.erase( it );
    }

    auto PhysicsWorld::SynchronizeVehicles() -> void {
        auto &registry{ mScene->GetRegistry() };
        eastl::vector<entt::entity> removed{};

        for ( const auto &[entity, state]: mVehicles ) {
            if ( !registry.valid( entity ) || !registry.all_of<scene::VehicleComponent, scene::RigidBodyComponent>( entity ) ) {
                removed.push_back( entity );
            }
        }

        for ( const auto entity: removed ) {
            RemoveVehicle( entity );
        }

        for ( auto [entity, vehicle, rigidBody, transform]: registry.view<scene::VehicleComponent, scene::RigidBodyComponent, scene::TransformComponent>().each() ) {
            auto *body{ rigidBody.IsValidBodyID() ? GetJoltBody( rigidBody.GetBodyID() ) : nullptr };
            const auto &world{ transform.GetWorldTransform() };
            const bool unitScale{ glm::abs( glm::length( core::float3{ world[0] } ) - 1.0f ) < 0.001f &&
                                  glm::abs( glm::length( core::float3{ world[1] } ) - 1.0f ) < 0.001f &&
                                  glm::abs( glm::length( core::float3{ world[2] } ) - 1.0f ) < 0.001f && glm::determinant( world ) > 0.0f };

            if ( !body || !body->IsDynamic() || body->IsSensor() || !unitScale || !vehicle.IsValid() ) {
                RemoveVehicle( entity );
                continue;
            }

            auto it{ mVehicles.find( entity ) };

            if ( it != mVehicles.end() && ( it->second.mChassis != body || !vehicle.HasSameSettings( it->second.mSettings ) ) ) {
                RemoveVehicle( entity );
                it = mVehicles.end();
            }

            if ( it == mVehicles.end() ) {
                VehicleState state{};
                state.mChassis = body;
                state.mOriginalCollisionGroup = body->GetCollisionGroup();
                state.mSettings = vehicle;

                if ( vehicle.GetVehicleType() != scene::VehicleType::eSixDof ) {
                    state.mConstraint = CreateVehicleConstraint( *body, vehicle );
                }

                it = mVehicles.emplace( entity, eastl::move( state ) ).first;

                if ( it->second.mConstraint ) {
                    mSimulationInfo->mPhysicsSystem.AddConstraint( it->second.mConstraint );
                    mSimulationInfo->mPhysicsSystem.AddStepListener( it->second.mConstraint );
                }
                else {
                    CreateSixDofVehicle( entity, *body, vehicle );
                }
            }

            const auto input = []( core::f32 value, core::f32 minimum ) {
                return glm::clamp( value, minimum, 1.0f );
            };
            const core::f32 throttle{ input( vehicle.mThrottle, -1.0f ) };
            const core::f32 steer{ input( vehicle.mSteer, -1.0f ) };
            const core::f32 brake{ input( vehicle.mBrake, 0.0f ) };
            const core::f32 handBrake{ input( vehicle.mHandBrake, 0.0f ) };

            // A sleeping chassis does not run the vehicle solver. Driver input
            // must wake it, just as in Jolt's sample, including steering at rest.
            if ( throttle != 0.0f || steer != 0.0f || brake != 0.0f || handBrake != 0.0f ) {
                mSimulationInfo->mBodyInterface->ActivateBody( body->GetID() );
            }

            UpdateVehicleInputs( entity, vehicle );
        }
    }

    auto PhysicsWorld::UpdateVehicleWheels() -> void {
        if ( mVehicles.empty() ) {
            return;
        }

        auto &registry{ mScene->GetRegistry() };

        for ( auto [entity, wheel, relation, transform]: registry.view<scene::VehicleWheelComponent, scene::RelationComponent, scene::TransformComponent>().each() ) {
            if ( !relation.HasParent() ) {
                continue;
            }

            auto *parent{ mScene->FindByID( *relation.GetParent() ) };

            if ( !parent ) {
                continue;
            }

            const auto it{ mVehicles.find( parent->Get() ) };

            if ( it != mVehicles.end() ) {
                const auto &state{ it->second };
                JPH::RMat44 pose{};

                if ( state.mConstraint && wheel.mIndex < state.mConstraint->GetWheels().size() ) {
                    pose = state.mConstraint->GetWheelWorldTransform( wheel.mIndex, JPH::Vec3::sAxisX(), JPH::Vec3::sAxisY() );
                }
                else if ( wheel.mIndex < state.mWheelBodies.size() ) {
                    // Cylinder bodies use local Y as axle; visual wheel bindings use local X.
                    pose = mSimulationInfo->mBodyInterface->GetWorldTransform( state.mWheelBodies[wheel.mIndex] ) * JPH::Mat44::sRotationZ( -.5f * JPH::JPH_PI );
                }
                else {
                    continue;
                }

                if ( !wheel.mFollowSpin ) {
                    // Jolt's wheel basis excludes axle rotation, so brake calipers
                    // retain steering and suspension without spinning with the rim.
                    JPH::Vec3 forward{}, up{}, right{};

                    if ( state.mConstraint ) {
                        state.mConstraint->GetWheelLocalBasis( state.mConstraint->GetWheel( wheel.mIndex ), forward, up, right );
                        const auto chassis{ state.mChassis->GetWorldTransform() };
                        right = chassis.Multiply3x3( right );
                        up = chassis.Multiply3x3( up );
                        forward = -chassis.Multiply3x3( forward );
                    }
                    else {
                        // Physical cylinder wheels supply their axle directly.
                        right = pose.GetAxisX();
                        const auto chassisUp{ state.mChassis->GetRotation() * JPH::Vec3::sAxisY() };
                        forward = right.Cross( chassisUp ).NormalizedOr( pose.GetAxisZ() );
                        up = forward.Cross( right );
                    }

                    pose = JPH::RMat44{ JPH::Vec4{ right, 0 }, JPH::Vec4{ up, 0 }, JPH::Vec4{ forward, 0 }, pose.GetTranslation() };
                }

                transform.SetTransform( glm::inverse( parent->GetComponent<scene::TransformComponent>().GetWorldTransform() ) * GetFloat4x4F( pose ) * wheel.mVisualCorrection );
            }
        }

        // Entities transform have changed update hierarchy
        mScene->UpdateWorldTransformations();
    }

    auto PhysicsWorld::CreateSixDofVehicle( entt::entity entity, JPH::Body &chassis, const scene::VehicleComponent &vehicle ) -> void {
        // VehicleSixDOFTest.cpp: physical cylinder wheels, suspension on Y and drive on X.
        // https://github.com/jrouwe/JoltPhysics/blob/e77f175595e64cb44218cc9d9d56fc365ad0e36a/Samples/Tests/Vehicle/VehicleSixDOFTest.cpp
        auto &state{ mVehicles.at( entity ) };
        JPH::Ref<JPH::GroupFilterTable> filter{ new JPH::GroupFilterTable{} };
        const JPH::CollisionGroup group{ filter, chassis.GetID().GetIndexAndSequenceNumber(), 0 };
        chassis.SetCollisionGroup( group );
        const auto wheels{ GetVehicleWheels( vehicle ) };

        for ( const auto &source: wheels ) {
            const bool left{ source.mPosition.x < 0 };
            const float travel{ .5f * ( source.mSuspensionMax - source.mSuspensionMin ) };
            const auto anchor{ chassis.GetWorldTransform() * GetFloat3F( source.mPosition ) };
            const auto position{ anchor + chassis.GetRotation() * JPH::Vec3{ 0, -travel, 0 } };
            JPH::Ref<JPH::CylinderShape> shape{ new JPH::CylinderShape{ .5f * source.mWidth, source.mRadius } };
            shape->SetDensity( 1.0e4f );
            JPH::BodyCreationSettings bodySettings{ shape, position,
                chassis.GetRotation() * JPH::Quat::sRotation( JPH::Vec3::sAxisZ(), .5f * JPH::JPH_PI ), JPH::EMotionType::Dynamic, kMovingLayer };
            bodySettings.mCollisionGroup = group;
            bodySettings.mFriction = 1;
            bodySettings.mUserData = chassis.GetUserData();
            auto *wheel{ mSimulationInfo->mBodyInterface->CreateBody( bodySettings ) };

            if ( !wheel ) {
                RemoveVehicle( entity );
                MKT_CORE_LOGGER_WARN( "Cannot create 6DOF wheel: physics body capacity exceeded." );
                return;
            }

            mSimulationInfo->mBodyInterface->AddBody( wheel->GetID(), JPH::EActivation::Activate );
            state.mWheelBodies.push_back( wheel->GetID() );

            JPH::SixDOFConstraintSettings settings{};
            settings.mPosition1 = anchor;
            settings.mPosition2 = position;
            settings.mAxisX1 = settings.mAxisX2 = chassis.GetRotation() * ( left ? -JPH::Vec3::sAxisX() : JPH::Vec3::sAxisX() );
            settings.mAxisY1 = settings.mAxisY2 = chassis.GetRotation().RotateAxisY();
            settings.MakeFixedAxis( JPH::SixDOFConstraintSettings::EAxis::TranslationX );
            settings.SetLimitedAxis( JPH::SixDOFConstraintSettings::EAxis::TranslationY, -travel, travel );
            settings.MakeFixedAxis( JPH::SixDOFConstraintSettings::EAxis::TranslationZ );
            settings.mMotorSettings[1] = JPH::MotorSettings{ source.mSuspensionFrequency, source.mSuspensionDamping, 1.0e5f, 0 };
            settings.MakeFreeAxis( JPH::SixDOFConstraintSettings::EAxis::RotationX );
            settings.mMotorSettings[3] = JPH::MotorSettings{ 2, 1, 0, .5e4f };
            settings.MakeFixedAxis( JPH::SixDOFConstraintSettings::EAxis::RotationZ );

            if ( source.mSteered ) {
                settings.SetLimitedAxis( JPH::SixDOFConstraintSettings::EAxis::RotationY, -source.mMaxSteerAngle, source.mMaxSteerAngle );

                // The rotating wheel frame requires both Y and Z steering motors, as in the sample.
                settings.mMotorSettings[4] = settings.mMotorSettings[5] = JPH::MotorSettings{ 10, 1, 0, 1.0e6f };
            }
            else {
                settings.MakeFixedAxis( JPH::SixDOFConstraintSettings::EAxis::RotationY );
            }

            JPH::Ref<JPH::SixDOFConstraint> constraint{ static_cast<JPH::SixDOFConstraint *>( settings.Create( chassis, *wheel ) ) };
            constraint->SetTargetPositionCS( JPH::Vec3{ 0, -travel, 0 } );
            constraint->SetMotorState( JPH::SixDOFConstraint::EAxis::TranslationY, JPH::EMotorState::Position );

            if ( source.mSteered ) {
                constraint->SetMotorState( JPH::SixDOFConstraint::EAxis::RotationY, JPH::EMotorState::Position );
                constraint->SetMotorState( JPH::SixDOFConstraint::EAxis::RotationZ, JPH::EMotorState::Position );
            }

            mSimulationInfo->mPhysicsSystem.AddConstraint( constraint );
            state.mWheelConstraints.push_back( constraint );
        }
    }

    auto PhysicsWorld::UpdateVehicleInputs( entt::entity entity, const scene::VehicleComponent &vehicle ) -> void {
        const auto it{ mVehicles.find( entity ) };

        if ( it == mVehicles.end() ) {
            return;
        }

        auto &state{ it->second };
        const auto throttle{ glm::clamp( vehicle.mThrottle, -1.0f, 1.0f ) };
        const auto steer{ glm::clamp( vehicle.mSteer, -1.0f, 1.0f ) };
        const auto brake{ glm::clamp( vehicle.mBrake, 0.0f, 1.0f ) };
        const auto handBrake{ glm::clamp( vehicle.mHandBrake, 0.0f, 1.0f ) };

        if ( vehicle.GetVehicleType() == scene::VehicleType::eSixDof ) {
            const auto wheels{ GetVehicleWheels( vehicle ) };
            const float speed{ state.mChassis->GetLinearVelocity().Dot( state.mChassis->GetRotation().RotateAxisZ() ) };
            const bool stopping{ brake > 0 || handBrake > 0 || throttle * speed < 0 };

            for ( core::u32 i{}; i < state.mWheelConstraints.size(); ++i ) {
                auto &constraint{ state.mWheelConstraints[i] };
                const auto &wheel{ wheels[i] };

                if ( wheel.mSteered ) {
                    constraint->SetTargetOrientationCS( JPH::Quat::sRotation( JPH::Vec3::sAxisY(), -steer * wheel.mMaxSteerAngle ) );
                }

                const bool drive{ wheel.mDriven && throttle != 0 };
                constraint->SetTargetAngularVelocityCS( JPH::Vec3{ stopping ? 0.0f : ( wheel.mPosition.x < 0 ? -1.0f : 1.0f ) * throttle * 10.0f * JPH::JPH_PI, 0, 0 } );
                constraint->SetMotorState( JPH::SixDOFConstraint::EAxis::RotationX, stopping || drive ? JPH::EMotorState::Velocity : JPH::EMotorState::Off );
            }
        }
        else if ( vehicle.GetVehicleType() == scene::VehicleType::eTracked ) {
            // TankTest's slow-track steering and stationary pivot turn.
            float forward{ throttle }, left{ 1 }, right{ 1 };
            const float speed{ state.mChassis->GetLinearVelocity().Dot( state.mChassis->GetRotation().RotateAxisZ() ) };

            if ( steer != 0 ) {
                auto &ratio{ steer < 0 ? left : right };

                if ( brake == 0 && handBrake == 0 && forward == 0 && glm::abs( speed ) < 1 ) {
                    ratio = -1;
                    forward = 1;
                }
                else {
                    ratio = 1.0f - .4f * glm::abs( steer );
                }
            }

            static_cast<JPH::TrackedVehicleController *>( state.mConstraint->GetController() )->SetDriverInput( forward, left, right, glm::max( brake, handBrake ) );
        }
        else {
            float pressure{ brake };

            if ( vehicle.GetVehicleType() == scene::VehicleType::eMotorcycle ) {
                // MotorcycleTest reduces braking while leaned to avoid spinning out.
                const auto gravity{ mSimulationInfo->mPhysicsSystem.GetGravity() };
                const auto up{ gravity.IsNearZero() ? JPH::Vec3::sAxisY() : -gravity.Normalized() };
                const float lean{ glm::abs( up.Cross( state.mChassis->GetRotation().RotateAxisY() ).Dot( state.mChassis->GetRotation().RotateAxisZ() ) ) };
                pressure *= ( 1 - lean ) * ( 1 - lean );
            }

            static_cast<JPH::WheeledVehicleController *>( state.mConstraint->GetController() )->SetDriverInput( throttle, steer, pressure, handBrake );
        }
    }
}// namespace mikoto::physics
