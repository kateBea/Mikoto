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

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Vehicle/TrackedVehicleController.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Physics/Jolt/JoltPhysicsWorldInternal.hh>
#include <Physics/Jolt/JoltUtility.hh>

namespace mikoto::physics::jolt {

    using namespace mikoto::core;

    // Six-DOF wheels ( VehicleSixDOFTest.cpp ): heavy cylinders, stiff suspension and steering
    // motors, and the wheel spin rate at full throttle.
    static constexpr core::f32 kWheelDensity{ 1.0e4f };
    static constexpr core::f32 kWheelFriction{ 1.0f };
    static constexpr core::f32 kSuspensionMaxForce{ 1.0e5f };
    static constexpr core::f32 kSteerMotorFrequency{ 10.0f };
    static constexpr core::f32 kSteerMotorTorque{ 1.0e6f };
    static constexpr core::f32 kAxleMotorFrequency{ 2.0f };
    static constexpr core::f32 kAxleMotorTorque{ 0.5e4f };
    static constexpr core::f32 kFullThrottleSpin{ 10.0f * JPH::JPH_PI };

    // Tracked vehicles ( TankTest ): the inner track's speed ratio while steering, and the speed
    // below which a steer at rest becomes a pivot turn.
    static constexpr core::f32 kTrackSteerRatio{ 0.4f };
    static constexpr core::f32 kPivotTurnSpeed{ 1.0f };

    // Debug views: slip means little below this speed, in meters per second; and how far below its rim a
    // six-DOF wheel still touches the ground, as a share of its radius.
    static constexpr core::f32 kSlowestSlip{ 0.5f };
    static constexpr core::f32 kSixDofReach{ 1.1f };

    JoltVehicleSimulation::JoltVehicleSimulation( JoltPhysicsWorld &world )
        : mWorld{ world } {
    }

    JoltVehicleSimulation::~JoltVehicleSimulation() {
        for ( auto &[id, record]: mVehicles ) {
            Release( record );
        }
    }

    auto JoltVehicleSimulation::CreateVehicle( const PhysicsActorID chassisActor, const scene::VehicleComponent &settings, eastl::string &error ) -> PhysicsVehicleID {
        MKT_BEGIN_PROFILER();
        error.clear();
        auto *chassis{ mWorld.GetBody( chassisActor ) };

        if ( !chassis || !chassis->IsDynamic() || chassis->IsSensor() ) {
            error = "A vehicle needs a dynamic, non-sensor chassis.";
            return {};
        }

        VehicleRecord record{};
        record.mChassis = chassis->GetID();
        record.mOriginalCollisionGroup = chassis->GetCollisionGroup();
        record.mWheels = GetVehicleWheels( settings );
        record.mIsTracked = settings.GetVehicleType() == scene::VehicleType::eTracked;
        record.mDriveGripScale = settings.mLongitudinalImpulseScale;

        if ( settings.GetVehicleType() != scene::VehicleType::eSixDof ) {
            record.mConstraint = CreateVehicleConstraint( *chassis, settings );
            mWorld.GetSystem().AddConstraint( record.mConstraint );
            mWorld.GetSystem().AddStepListener( record.mConstraint );
        }
        else if ( !CreateSixDofWheels( record, *chassis, settings ) ) {
            Release( record );
            error = "Cannot create six-DOF wheels: physics body capacity exceeded.";
            return {};
        }

        const PhysicsVehicleID id{ mNextID++ };
        mVehicles.emplace( id.mValue, eastl::move( record ) );

        return id;
    }

    auto JoltVehicleSimulation::Release( VehicleRecord &record ) -> void {
        auto &system{ mWorld.GetSystem() };
        auto &bodyInterface{ mWorld.GetBodyInterface() };

        // Both registrations reach the chassis: detach before it is recooked or destroyed.
        if ( record.mConstraint ) {
            system.RemoveStepListener( record.mConstraint );
            system.RemoveConstraint( record.mConstraint );
        }

        for ( auto &wheel: record.mWheelConstraints ) {
            system.RemoveConstraint( wheel );
        }

        for ( const auto wheel: record.mWheelBodies ) {
            bodyInterface.RemoveBody( wheel );
            bodyInterface.DestroyBody( wheel );
        }

        if ( auto *chassis{ mWorld.GetBody( JoltPhysicsWorld::ToActorID( record.mChassis ) ) } ) {
            chassis->SetCollisionGroup( record.mOriginalCollisionGroup );
        }

        record = {};
    }

    auto JoltVehicleSimulation::DestroyVehicle( const PhysicsVehicleID vehicle ) -> void {
        const auto found{ mVehicles.find( vehicle.mValue ) };

        if ( found != mVehicles.end() ) {
            Release( found->second );
            mVehicles.erase( found );
        }
    }

    // VehicleSixDOFTest.cpp: physical cylinder wheels, suspension on Y and drive on X.
    // https://github.com/jrouwe/JoltPhysics/blob/e77f175595e64cb44218cc9d9d56fc365ad0e36a/Samples/Tests/Vehicle/VehicleSixDOFTest.cpp
    auto JoltVehicleSimulation::CreateSixDofWheels( VehicleRecord &record, JPH::Body &chassis, const scene::VehicleComponent &vehicle ) -> bool {
        auto &bodyInterface{ mWorld.GetBodyInterface() };
        JPH::Ref<JPH::GroupFilterTable> filter{ new JPH::GroupFilterTable{} };
        const JPH::CollisionGroup group{ filter, chassis.GetID().GetIndexAndSequenceNumber(), 0 };
        chassis.SetCollisionGroup( group );

        for ( const auto &source: GetVehicleWheels( vehicle ) ) {
            const bool left{ source.mPosition.x < 0 };
            const float travel{ .5f * ( source.mSuspensionMax - source.mSuspensionMin ) };
            const auto anchor{ chassis.GetWorldTransform() * ToJolt( source.mPosition ) };
            const auto position{ anchor + chassis.GetRotation() * JPH::Vec3{ 0, -travel, 0 } };

            JPH::Ref<JPH::CylinderShape> shape{ new JPH::CylinderShape{ .5f * source.mWidth, source.mRadius } };
            shape->SetDensity( kWheelDensity );

            JPH::BodyCreationSettings bodySettings{ shape, position,
                chassis.GetRotation() * JPH::Quat::sRotation( JPH::Vec3::sAxisZ(), .5f * JPH::JPH_PI ), JPH::EMotionType::Dynamic, chassis.GetObjectLayer() };
            bodySettings.mCollisionGroup = group;
            bodySettings.mFriction = kWheelFriction;
            bodySettings.mUserData = chassis.GetUserData();
            auto *wheel{ bodyInterface.CreateBody( bodySettings ) };

            if ( !wheel ) {
                return false;
            }

            bodyInterface.AddBody( wheel->GetID(), JPH::EActivation::Activate );
            record.mWheelBodies.push_back( wheel->GetID() );

            JPH::SixDOFConstraintSettings settings{};
            settings.mPosition1 = anchor;
            settings.mPosition2 = position;
            settings.mAxisX1 = settings.mAxisX2 = chassis.GetRotation() * ( left ? -JPH::Vec3::sAxisX() : JPH::Vec3::sAxisX() );
            settings.mAxisY1 = settings.mAxisY2 = chassis.GetRotation().RotateAxisY();
            settings.MakeFixedAxis( JPH::SixDOFConstraintSettings::EAxis::TranslationX );
            settings.SetLimitedAxis( JPH::SixDOFConstraintSettings::EAxis::TranslationY, -travel, travel );
            settings.MakeFixedAxis( JPH::SixDOFConstraintSettings::EAxis::TranslationZ );
            settings.mMotorSettings[1] = JPH::MotorSettings{ source.mSuspensionFrequency, source.mSuspensionDamping, kSuspensionMaxForce, 0 };
            settings.MakeFreeAxis( JPH::SixDOFConstraintSettings::EAxis::RotationX );
            settings.mMotorSettings[3] = JPH::MotorSettings{ kAxleMotorFrequency, 1, 0, kAxleMotorTorque };
            settings.MakeFixedAxis( JPH::SixDOFConstraintSettings::EAxis::RotationZ );

            if ( source.mSteered ) {
                settings.SetLimitedAxis( JPH::SixDOFConstraintSettings::EAxis::RotationY, -source.mMaxSteerAngle, source.mMaxSteerAngle );

                // The rotating wheel frame requires both Y and Z steering motors, as in the sample.
                settings.mMotorSettings[4] = settings.mMotorSettings[5] = JPH::MotorSettings{ kSteerMotorFrequency, 1, 0, kSteerMotorTorque };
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

            mWorld.GetSystem().AddConstraint( constraint );
            record.mWheelConstraints.push_back( constraint );
        }

        return true;
    }

    auto JoltVehicleSimulation::SetVehicleInput( const PhysicsVehicleID vehicle, const scene::VehicleComponent &settings ) -> void {
        const auto found{ mVehicles.find( vehicle.mValue ) };
        auto *chassis{ found == mVehicles.end() ? nullptr : mWorld.GetBody( JoltPhysicsWorld::ToActorID( found->second.mChassis ) ) };

        if ( !chassis ) {
            return;
        }

        auto &record{ found->second };
        const auto throttle{ glm::clamp( settings.mThrottle, -1.0f, 1.0f ) };
        const auto steer{ glm::clamp( settings.mSteer, -1.0f, 1.0f ) };
        const auto brake{ glm::clamp( settings.mBrake, 0.0f, 1.0f ) };
        const auto handBrake{ glm::clamp( settings.mHandBrake, 0.0f, 1.0f ) };

        // A sleeping chassis does not run the vehicle solver. Driver input must wake it, as in
        // Jolt's sample, including steering at rest.
        if ( throttle != 0.0f || steer != 0.0f || brake != 0.0f || handBrake != 0.0f ) {
            mWorld.GetBodyInterface().ActivateBody( chassis->GetID() );
        }

        const float speed{ chassis->GetLinearVelocity().Dot( chassis->GetRotation().RotateAxisZ() ) };

        if ( settings.GetVehicleType() == scene::VehicleType::eSixDof ) {
            const auto wheels{ GetVehicleWheels( settings ) };
            const bool stopping{ brake > 0 || handBrake > 0 || throttle * speed < 0 };

            for ( core::u32 i{}; i < record.mWheelConstraints.size() && i < wheels.size(); ++i ) {
                auto &constraint{ record.mWheelConstraints[i] };
                const auto &wheel{ wheels[i] };

                if ( wheel.mSteered ) {
                    constraint->SetTargetOrientationCS( JPH::Quat::sRotation( JPH::Vec3::sAxisY(), -steer * wheel.mMaxSteerAngle ) );
                }

                const bool drive{ wheel.mDriven && throttle != 0 };
                const float side{ wheel.mPosition.x < 0 ? -1.0f : 1.0f };
                constraint->SetTargetAngularVelocityCS( JPH::Vec3{ stopping ? 0.0f : side * throttle * kFullThrottleSpin, 0, 0 } );
                constraint->SetMotorState( JPH::SixDOFConstraint::EAxis::RotationX, stopping || drive ? JPH::EMotorState::Velocity : JPH::EMotorState::Off );
            }
        }
        else if ( settings.GetVehicleType() == scene::VehicleType::eTracked ) {
            // TankTest's slow-track steering and stationary pivot turn.
            float forward{ throttle }, left{ 1 }, right{ 1 };

            if ( steer != 0 ) {
                auto &ratio{ steer < 0 ? left : right };

                if ( brake == 0 && handBrake == 0 && forward == 0 && glm::abs( speed ) < kPivotTurnSpeed ) {
                    ratio = -1;
                    forward = 1;
                }
                else {
                    ratio = 1.0f - kTrackSteerRatio * glm::abs( steer );
                }
            }

            static_cast<JPH::TrackedVehicleController *>( record.mConstraint->GetController() )->SetDriverInput( forward, left, right, glm::max( brake, handBrake ) );
        }
        else if ( record.mConstraint ) {
            float pressure{ brake };

            if ( settings.GetVehicleType() == scene::VehicleType::eMotorcycle ) {
                // MotorcycleTest reduces braking while leaned to avoid spinning out.
                const auto gravity{ mWorld.GetSystem().GetGravity() };
                const auto up{ gravity.IsNearZero() ? JPH::Vec3::sAxisY() : -gravity.Normalized() };
                const float lean{ glm::abs( up.Cross( chassis->GetRotation().RotateAxisY() ).Dot( chassis->GetRotation().RotateAxisZ() ) ) };
                pressure *= ( 1 - lean ) * ( 1 - lean );
            }

            static_cast<JPH::WheeledVehicleController *>( record.mConstraint->GetController() )->SetDriverInput( throttle, steer, pressure, handBrake );
        }
    }

    auto JoltVehicleSimulation::ReadWheelLocalTransform( const PhysicsVehicleID vehicle, const core::u32 wheel, const bool followSpin, core::float4x4 &result ) const -> bool {
        const auto found{ mVehicles.find( vehicle.mValue ) };
        const auto *chassis{ found == mVehicles.end() ? nullptr : mWorld.GetBody( JoltPhysicsWorld::ToActorID( found->second.mChassis ) ) };

        if ( !chassis ) {
            return false;
        }

        const auto &record{ found->second };
        JPH::RMat44 pose{};

        if ( record.mConstraint && wheel < record.mConstraint->GetWheels().size() ) {
            pose = record.mConstraint->GetWheelWorldTransform( wheel, JPH::Vec3::sAxisX(), JPH::Vec3::sAxisY() );
        }
        else if ( wheel < record.mWheelBodies.size() ) {
            // Cylinder bodies use local Y as axle; visual wheel bindings use local X.
            const auto *body{ mWorld.GetBody( JoltPhysicsWorld::ToActorID( record.mWheelBodies[wheel] ) ) };

            if ( !body ) {
                return false;
            }

            pose = body->GetWorldTransform() * JPH::Mat44::sRotationZ( -.5f * JPH::JPH_PI );
        }
        else {
            return false;
        }

        if ( !followSpin ) {
            // Jolt's wheel basis excludes axle rotation, so brake calipers retain steering and
            // suspension without spinning with the rim.
            JPH::Vec3 forward{}, up{}, right{};

            if ( record.mConstraint ) {
                record.mConstraint->GetWheelLocalBasis( record.mConstraint->GetWheel( wheel ), forward, up, right );
                const auto chassisTransform{ chassis->GetWorldTransform() };
                right = chassisTransform.Multiply3x3( right );
                up = chassisTransform.Multiply3x3( up );
                forward = -chassisTransform.Multiply3x3( forward );
            }
            else {
                // Physical cylinder wheels supply their axle directly.
                right = pose.GetAxisX();
                const auto chassisUp{ chassis->GetRotation() * JPH::Vec3::sAxisY() };
                forward = right.Cross( chassisUp ).NormalizedOr( pose.GetAxisZ() );
                up = forward.Cross( right );
            }

            pose = JPH::RMat44{ JPH::Vec4{ right, 0 }, JPH::Vec4{ up, 0 }, JPH::Vec4{ forward, 0 }, pose.GetTranslation() };
        }

        // Into the chassis's frame at this same step: absolute positions cancel, so float suffices.
        // The basis stays as Jolt built it, which need not be a pure rotation.
        const auto local{ ( chassis->GetWorldTransform().InversedRotationTranslation() * pose ).ToMat44() };

        for ( core::i32 column{}; column < 4; ++column ) {
            result[column] = core::float4{ ToFloat3( local.GetColumn3( column ) ), column == 3 ? 1.0f : 0.0f };
        }

        return true;
    }

    // How the tire moves over the ground: @p velocity is the wheel's against what it stands on.
    static auto ReadSlip( const core::float3 &velocity, const core::f32 spin, PhysicsWheelState &wheel ) -> void {
        const auto forward{ glm::dot( velocity, wheel.mContactForward ) };
        const auto side{ glm::dot( velocity, wheel.mContactSide ) };
        const auto rolling{ spin * wheel.mRadius };
        const auto fastest{ glm::max( glm::abs( forward ), glm::abs( rolling ) ) };

        // Backward, a tire that turns faster still spins.
        const auto direction{ glm::abs( forward ) > kSlowestSlip ? glm::sign( forward ) : glm::sign( rolling ) };
        wheel.mSlip = fastest > kSlowestSlip ? glm::clamp( direction * ( rolling - forward ) / fastest, -1.0f, 1.0f ) : 0.0f;
        wheel.mSlipAngle = glm::length( core::float2{ forward, side } ) > kSlowestSlip ? glm::atan( glm::abs( side ), glm::abs( forward ) ) : 0.0f;
    }

    static auto ReadDrive( const JPH::VehicleEngine &engine, const JPH::VehicleTransmission &transmission, PhysicsVehicleState &state ) -> void {
        state.mHasEngine = true;
        state.mEngineSpeed = engine.GetCurrentRPM();
        state.mFastestEngineSpeed = engine.mMaxRPM;
        state.mGear = transmission.GetCurrentGear();
    }

    auto JoltVehicleSimulation::ReadVehicleState( const PhysicsVehicleID vehicle, PhysicsVehicleState &state ) const -> bool {
        const auto found{ mVehicles.find( vehicle.mValue ) };
        const auto *chassis{ found == mVehicles.end() ? nullptr : mWorld.GetBody( JoltPhysicsWorld::ToActorID( found->second.mChassis ) ) };

        if ( !chassis ) {
            return false;
        }

        MKT_BEGIN_PROFILER();

        const auto &record{ found->second };
        const auto velocity{ chassis->GetLinearVelocity() };
        const auto gravity{ mWorld.GetSystem().GetGravity().Length() };
        const auto step{ mWorld.GetLastStep() };
        const auto inverseStep{ step > 0.0f ? 1.0f / step : 0.0f };

        state.mCenterOfMass = ToDouble3( chassis->GetCenterOfMassPosition() );
        state.mVelocity = ToFloat3( velocity );
        state.mSpeed = velocity.Dot( chassis->GetRotation().RotateAxisZ() );
        state.mWeight = gravity / chassis->GetMotionProperties()->GetInverseMass();
        state.mIsAsleep = !chassis->IsActive();
        state.mHasEngine = false;
        state.mWheels.clear();

        if ( !record.mConstraint ) {
            ReadSixDofWheels( record, *chassis, inverseStep, state );
            return true;
        }

        const auto *controller{ record.mConstraint->GetController() };

        if ( record.mIsTracked ) {
            const auto &tracked{ static_cast<const JPH::TrackedVehicleController &>( *controller ) };
            ReadDrive( tracked.GetEngine(), tracked.GetTransmission(), state );
        }
        else {
            const auto &wheeled{ static_cast<const JPH::WheeledVehicleController &>( *controller ) };
            ReadDrive( wheeled.GetEngine(), wheeled.GetTransmission(), state );
        }

        ReadConstraintWheels( record, *chassis, inverseStep, state );
        return true;
    }

    auto JoltVehicleSimulation::ReadConstraintWheels( const VehicleRecord &record, const JPH::Body &chassis, const core::f32 inverseStep, PhysicsVehicleState &state ) -> void {
        const auto pose{ chassis.GetWorldTransform() };
        const auto &wheels{ record.mConstraint->GetWheels() };

        for ( JPH::uint index{}; index < wheels.size(); ++index ) {
            const auto &source{ *wheels[index] };
            const auto &settings{ *source.GetSettings() };
            const auto rolling{ record.mConstraint->GetWheelWorldTransform( index, JPH::Vec3::sAxisX(), JPH::Vec3::sAxisY() ) };

            JPH::Vec3 forward{};
            JPH::Vec3 up{};
            JPH::Vec3 right{};
            record.mConstraint->GetWheelLocalBasis( &source, forward, up, right );

            auto &wheel{ state.mWheels.push_back() };
            wheel.mCenter = ToDouble3( rolling.GetTranslation() );
            wheel.mForward = ToFloat3( pose.Multiply3x3( forward ) );
            wheel.mUp = ToFloat3( pose.Multiply3x3( up ) );
            wheel.mAxle = ToFloat3( pose.Multiply3x3( right ) );
            wheel.mSpoke = ToFloat3( rolling.GetAxisY() );
            wheel.mRadius = settings.mRadius;
            wheel.mWidth = settings.mWidth;
            wheel.mSteerAngle = source.GetSteerAngle();

            wheel.mAttachment = ToDouble3( pose * settings.mPosition );
            wheel.mSuspensionDirection = ToFloat3( pose.Multiply3x3( settings.mSuspensionDirection ) );
            wheel.mSuspensionLength = source.GetSuspensionLength();
            wheel.mShortestSuspension = settings.mSuspensionMinLength;
            wheel.mLongestSuspension = settings.mSuspensionMaxLength;
            wheel.mIsTouching = source.HasContact();

            if ( !wheel.mIsTouching ) {
                continue;
            }

            wheel.mContact = ToDouble3( source.GetContactPosition() );
            wheel.mContactNormal = ToFloat3( source.GetContactNormal() );
            wheel.mContactForward = ToFloat3( source.GetContactLongitudinal() );
            wheel.mContactSide = ToFloat3( source.GetContactLateral() );
            wheel.mLoad = source.GetSuspensionLambda() * inverseStep;
            wheel.mDriveForce = source.GetLongitudinalLambda() * inverseStep;
            wheel.mSideForce = source.GetLateralLambda() * inverseStep;

            // The limits that CreateVehicleConstraint gives the solver.
            if ( record.mIsTracked ) {
                const auto &tire{ static_cast<const JPH::WheelTV &>( source ) };
                wheel.mDriveGrip = tire.mCombinedLongitudinalFriction * wheel.mLoad;
                wheel.mSideGrip = tire.mCombinedLateralFriction * wheel.mLoad;
            }
            else {
                const auto &tire{ static_cast<const JPH::WheelWV &>( source ) };
                wheel.mDriveGrip = tire.mCombinedLongitudinalFriction * wheel.mLoad * record.mDriveGripScale;
                wheel.mSideGrip = tire.mCombinedLateralFriction * wheel.mLoad;
            }

            ReadSlip( ToFloat3( chassis.GetPointVelocity( source.GetContactPosition() ) - source.GetContactPointVelocity() ), source.GetAngularVelocity(), wheel );
        }
    }

    // Six-DOF wheels are bodies of their own, so the ground is looked for below each, and what their tires
    // pass on isn't known.
    auto JoltVehicleSimulation::ReadSixDofWheels( const VehicleRecord &record, const JPH::Body &chassis, const core::f32 inverseStep, PhysicsVehicleState &state ) const -> void {
        JPH::IgnoreMultipleBodiesFilter others{};
        others.Reserve( static_cast<JPH::uint>( record.mWheelBodies.size() + 1 ) );
        others.IgnoreBody( record.mChassis );

        for ( const auto id: record.mWheelBodies ) {
            others.IgnoreBody( id );
        }

        const auto pose{ chassis.GetWorldTransform() };
        const auto up{ chassis.GetRotation().RotateAxisY() };

        for ( core::usize index{}; index < record.mWheelBodies.size() && index < record.mWheels.size(); ++index ) {
            const auto *body{ mWorld.GetBody( JoltPhysicsWorld::ToActorID( record.mWheelBodies[index] ) ) };

            if ( !body ) {
                continue;
            }

            // The cylinder's own axis is its axle; it is steered with the body.
            const auto &description{ record.mWheels[index] };
            const auto center{ body->GetCenterOfMassPosition() };
            const auto axle{ body->GetRotation().RotateAxisY() };
            const auto forward{ axle.Cross( up ).NormalizedOr( chassis.GetRotation().RotateAxisZ() ) };
            const auto facing{ forward.Dot( chassis.GetRotation().RotateAxisZ() ) < 0.0f ? -forward : forward };
            const auto attachment{ pose * ToJolt( description.mPosition ) };
            const auto travel{ 0.5f * ( description.mSuspensionMax - description.mSuspensionMin ) };

            auto &wheel{ state.mWheels.push_back() };
            wheel.mCenter = ToDouble3( center );
            wheel.mForward = ToFloat3( facing );
            wheel.mUp = ToFloat3( up );
            wheel.mAxle = ToFloat3( axle );
            wheel.mSpoke = ToFloat3( body->GetRotation().RotateAxisX() );
            wheel.mRadius = description.mRadius;
            wheel.mWidth = description.mWidth;
            wheel.mSteerAngle = glm::asin( glm::clamp( facing.Dot( chassis.GetRotation().RotateAxisX() ), -1.0f, 1.0f ) );

            // It moves up and down around its attachment.
            wheel.mAttachment = ToDouble3( attachment );
            wheel.mSuspensionDirection = ToFloat3( -up );
            wheel.mSuspensionLength = -up.Dot( JPH::Vec3{ center - attachment } );
            wheel.mShortestSuspension = -travel;
            wheel.mLongestSuspension = travel;
            wheel.mLoad = glm::abs( record.mWheelConstraints[index]->GetTotalLambdaMotorTranslation().GetY() + record.mWheelConstraints[index]->GetTotalLambdaPosition().GetY() ) * inverseStep;

            const JPH::RRayCast ray{ center, -up * description.mRadius * kSixDofReach };
            JPH::RayCastResult hit{};

            if ( !mWorld.GetSystem().GetNarrowPhaseQuery().CastRay( ray, hit, {}, {}, others ) ) {
                continue;
            }

            const JPH::BodyLockRead ground{ mWorld.GetSystem().GetBodyLockInterface(), hit.mBodyID };

            if ( !ground.Succeeded() ) {
                continue;
            }

            const auto contact{ ray.GetPointOnRay( hit.mFraction ) };
            const auto normal{ ground.GetBody().GetWorldSpaceSurfaceNormal( hit.mSubShapeID2, contact ) };
            const auto along{ ( facing - normal * facing.Dot( normal ) ).NormalizedOr( facing ) };
            wheel.mIsTouching = true;
            wheel.mContact = ToDouble3( contact );
            wheel.mContactNormal = ToFloat3( normal );
            wheel.mContactForward = ToFloat3( along );
            wheel.mContactSide = ToFloat3( along.Cross( normal ) );

            // Turning around the axle moves the lowest point against the way the wheel goes.
            const auto spin{ body->GetAngularVelocity().Dot( up.Cross( facing ) ) };
            ReadSlip( ToFloat3( body->GetLinearVelocity() - ground.GetBody().GetPointVelocity( contact ) ), spin, wheel );
        }
    }
}// namespace mikoto::physics::jolt
