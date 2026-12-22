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

#include <type_traits>

#include <EASTL/variant.h>

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Constraints/ConeConstraint.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/GearConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PathConstraint.h>
#include <Jolt/Physics/Constraints/PathConstraintPathHermite.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/PulleyConstraint.h>
#include <Jolt/Physics/Constraints/RackAndPinionConstraint.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Physics/Jolt/JoltPhysicsWorldInternal.hh>

namespace mikoto::physics::jolt {

    using namespace mikoto::core;
    using namespace mikoto::scene;

    MKT_NODISCARD static auto Vec( const core::float3 &v ) -> JPH::Vec3 {
        return { v.x, v.y, v.z };
    }

    MKT_NODISCARD static auto Quat( const core::quat &q ) -> JPH::Quat {
        if ( glm::dot( q, q ) < .0001f ) {
            MKT_THROW_RUNTIME_ERROR( "Joint rotation must be nonzero." );
        }

        return JPH::Quat{ q.x, q.y, q.z, q.w }.Normalized();
    }

    MKT_NODISCARD static auto Spring( const JointSpringSettings &source ) -> JPH::SpringSettings {
        if ( source.mFrequency < 0 || source.mDamping < 0 ) {
            MKT_THROW_RUNTIME_ERROR( "Joint spring frequency and damping must be nonnegative." );
        }

        return { JPH::ESpringMode::FrequencyAndDamping, source.mFrequency, source.mDamping };
    }

    MKT_NODISCARD static auto Motor( const JointMotorSettings &source, bool angular = false ) -> JPH::MotorSettings {
        JPH::MotorSettings motor{};
        motor.mSpringSettings = Spring( source.mSpring );

        if ( source.mMaxForceOrTorque < 0 ) {
            MKT_THROW_RUNTIME_ERROR( "Joint motor limit must be nonnegative." );
        }

        if ( angular ) {
            motor.SetTorqueLimit( source.mMaxForceOrTorque );
        }
        else {
            motor.SetForceLimit( source.mMaxForceOrTorque );
        }

        return motor;
    }

    MKT_NODISCARD static auto MotorState( JointMotorMode mode ) -> JPH::EMotorState {
        switch ( mode ) {
            case JointMotorMode::eOff:
                return JPH::EMotorState::Off;
            case JointMotorMode::eVelocity:
                return JPH::EMotorState::Velocity;
            case JointMotorMode::ePosition:
                return JPH::EMotorState::Position;
        }

        MKT_THROW_RUNTIME_ERROR( "Invalid joint motor mode." );
    }

    static auto CheckLimits( float minimum, float maximum ) -> void {
        if ( minimum > maximum ) {
            MKT_THROW_RUNTIME_ERROR( "Joint minimum must not exceed maximum." );
        }
    }


    struct JointFrame {
        JPH::RVec3 mPoint;
        JPH::Quat mRotation;
        auto X() const -> JPH::Vec3 {
            return mRotation.RotateAxisX();
        }

        auto Y() const -> JPH::Vec3 {
            return mRotation.RotateAxisY();
        }
    };

    static auto Frame( const JPH::Body &body, const core::float3 &anchor, const core::quat &rotation ) -> JointFrame {
        // Anchored to the world: the anchor is an absolute world point.
        if ( &body == &JPH::Body::sFixedToWorld ) {
            return { JPH::RVec3{ Vec( anchor ) }, Quat( rotation ) };
        }

        return { body.GetWorldTransform() * Vec( anchor ), body.GetRotation() * Quat( rotation ) };
    }

    // Limits, springs and motors, which a running joint also takes in place ( UpdateJoint ).
    static auto Configure( const DistanceJointComponent &joint, JPH::DistanceConstraint &constraint ) -> void {
        CheckLimits( joint.GetMinDistance(), joint.GetMaxDistance() );

        if ( joint.GetMinDistance() < 0 ) {
            MKT_THROW_RUNTIME_ERROR( "Distance must be nonnegative." );
        }

        constraint.SetDistance( joint.GetMinDistance(), joint.GetMaxDistance() );
        constraint.SetLimitsSpringSettings( Spring( joint.GetSpring() ) );
    }

    static auto Configure( const HingeJointComponent &joint, JPH::HingeConstraint &constraint ) -> void {
        const auto &motor{ joint.GetMotor() };
        CheckLimits( joint.GetMinAngle(), joint.GetMaxAngle() );

        if ( joint.GetMinAngle() < -JPH::JPH_PI || joint.GetMaxAngle() > JPH::JPH_PI ) {
            MKT_THROW_RUNTIME_ERROR( "Hinge limits must lie in [-pi, pi]." );
        }

        constraint.SetLimits( joint.GetMinAngle(), joint.GetMaxAngle() );
        constraint.SetLimitsSpringSettings( Spring( joint.GetLimitSpring() ) );
        constraint.GetMotorSettings() = Motor( motor, true );
        constraint.SetMotorState( MotorState( motor.mMode ) );
        constraint.SetTargetAngle( motor.mTargetPosition );
        constraint.SetTargetAngularVelocity( motor.mTargetVelocity );
    }

    static auto Configure( const SliderJointComponent &joint, JPH::SliderConstraint &constraint ) -> void {
        const auto &motor{ joint.GetMotor() };
        CheckLimits( joint.GetMinDistance(), joint.GetMaxDistance() );

        if ( joint.GetMinDistance() > 0 || joint.GetMaxDistance() < 0 ) {
            MKT_THROW_RUNTIME_ERROR( "Slider limits must include zero." );
        }

        constraint.SetLimits( joint.GetMinDistance(), joint.GetMaxDistance() );
        constraint.SetLimitsSpringSettings( Spring( joint.GetLimitSpring() ) );
        constraint.GetMotorSettings() = Motor( motor );
        constraint.SetMotorState( MotorState( motor.mMode ) );
        constraint.SetTargetPosition( motor.mTargetPosition );
        constraint.SetTargetVelocity( motor.mTargetVelocity );
    }

    template<typename T>
    static auto CreateJoint( const T &joint, JPH::Body &a, JPH::Body &b, JPH::Constraint *dependencyA, JPH::Constraint *dependencyB ) -> JPH::Ref<JPH::TwoBodyConstraint> {
        // The settings/drive calls below follow the corresponding Samples/Tests/Constraints/*Test.cpp.
        // https://github.com/jrouwe/JoltPhysics/tree/e77f175595e64cb44218cc9d9d56fc365ad0e36a/Samples/Tests/Constraints
        const auto fa{ Frame( a, joint.GetAnchorA(), joint.GetRotationA() ) };
        const auto fb{ Frame( b, joint.GetAnchorB(), joint.GetRotationB() ) };

        if constexpr ( std::is_same_v<T, DistanceJointComponent> ) {
            JPH::DistanceConstraintSettings s{};
            s.mPoint1 = fa.mPoint;
            s.mPoint2 = fb.mPoint;

            JPH::Ref<JPH::DistanceConstraint> c{ static_cast<JPH::DistanceConstraint *>( s.Create( a, b ) ) };
            Configure( joint, *c );

            return c.GetPtr();
        }
        else if constexpr ( std::is_same_v<T, PointJointComponent> ) {
            JPH::PointConstraintSettings s{};
            s.mPoint1 = fa.mPoint;
            s.mPoint2 = fb.mPoint;

            return s.Create( a, b );
        }
        else if constexpr ( std::is_same_v<T, FixedJointComponent> ) {
            JPH::FixedConstraintSettings s{};
            s.mPoint1 = fa.mPoint;
            s.mPoint2 = fb.mPoint;
            s.mAxisX1 = fa.X();
            s.mAxisY1 = fa.Y();
            s.mAxisX2 = fb.X();
            s.mAxisY2 = fb.Y();

            return s.Create( a, b );
        }
        else if constexpr ( std::is_same_v<T, HingeJointComponent> || std::is_same_v<T, SliderJointComponent> ) {
            constexpr bool hinge{ std::is_same_v<T, HingeJointComponent> };
            using Settings = std::conditional_t<hinge, JPH::HingeConstraintSettings, JPH::SliderConstraintSettings>;
            using Constraint = std::conditional_t<hinge, JPH::HingeConstraint, JPH::SliderConstraint>;
            Settings s{};
            s.mPoint1 = fa.mPoint;
            s.mPoint2 = fb.mPoint;
            s.mNormalAxis1 = fa.Y();
            s.mNormalAxis2 = fb.Y();

            if constexpr ( hinge ) {
                s.mHingeAxis1 = fa.X();
                s.mHingeAxis2 = fb.X();
            }
            else {
                s.mAutoDetectPoint = false;
                s.mSliderAxis1 = fa.X();
                s.mSliderAxis2 = fb.X();
            }

            JPH::Ref<Constraint> c{ static_cast<Constraint *>( s.Create( a, b ) ) };
            Configure( joint, *c );

            return c.GetPtr();
        }
        else if constexpr ( std::is_same_v<T, ConeJointComponent> ) {
            if ( joint.GetHalfConeAngle() < 0 || joint.GetHalfConeAngle() > JPH::JPH_PI ) {
                MKT_THROW_RUNTIME_ERROR( "Cone angle must lie in [0, pi]." );
            }

            JPH::ConeConstraintSettings s{};
            s.mPoint1 = fa.mPoint;
            s.mPoint2 = fb.mPoint;
            s.mTwistAxis1 = fa.X();
            s.mTwistAxis2 = fb.X();
            s.mHalfConeAngle = joint.GetHalfConeAngle();

            return s.Create( a, b );
        }
        else if constexpr ( std::is_same_v<T, SwingTwistJointComponent> ) {
            JPH::SwingTwistConstraintSettings s{};
            s.mPosition1 = fa.mPoint;
            s.mPosition2 = fb.mPoint;
            s.mTwistAxis1 = fa.X();
            s.mTwistAxis2 = fb.X();
            s.mPlaneAxis1 = fa.Y();
            s.mPlaneAxis2 = fb.Y();
            s.mNormalHalfConeAngle = joint.GetNormalHalfConeAngle();
            s.mPlaneHalfConeAngle = joint.GetPlaneHalfConeAngle();
            s.mTwistMinAngle = joint.GetMinTwistAngle();
            s.mTwistMaxAngle = joint.GetMaxTwistAngle();
            CheckLimits( s.mTwistMinAngle, s.mTwistMaxAngle );

            if ( s.mNormalHalfConeAngle < 0 || s.mNormalHalfConeAngle > JPH::JPH_PI || s.mPlaneHalfConeAngle < 0 || s.mPlaneHalfConeAngle > JPH::JPH_PI || s.mTwistMinAngle < -JPH::JPH_PI || s.mTwistMaxAngle > JPH::JPH_PI ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid swing/twist limits." );
            }

            const auto &motors{ joint.GetMotors() };

            if ( motors[1].mMode != motors[2].mMode ) {
                MKT_THROW_RUNTIME_ERROR( "Jolt uses one shared mode for both swing motors." );
            }

            s.mTwistMotorSettings = Motor( motors[0], true );
            s.mSwingMotorSettings = Motor( motors[1], true );

            JPH::Ref<JPH::SwingTwistConstraint> c{ static_cast<JPH::SwingTwistConstraint *>( s.Create( a, b ) ) };
            c->SetTwistMotorState( MotorState( motors[0].mMode ) );
            c->SetSwingMotorState( MotorState( motors[1].mMode ) );
            c->SetTargetAngularVelocityCS( JPH::Vec3{ motors[0].mTargetVelocity, motors[1].mTargetVelocity, motors[2].mTargetVelocity } );
            c->SetTargetOrientationCS( JPH::Quat::sEulerAngles( JPH::Vec3{ motors[0].mTargetPosition, motors[1].mTargetPosition, motors[2].mTargetPosition } ) );

            return c.GetPtr();
        }
        else if constexpr ( std::is_same_v<T, SixDofJointComponent> ) {
            JPH::SixDOFConstraintSettings s{};
            s.mPosition1 = fa.mPoint;
            s.mPosition2 = fb.mPoint;
            s.mAxisX1 = fa.X();
            s.mAxisY1 = fa.Y();
            s.mAxisX2 = fb.X();
            s.mAxisY2 = fb.Y();
            const auto &motors{ joint.GetMotors() };
            JPH::Vec3 position{}, rotation{}, velocity{}, angular{};

            // Each translation/rotation axis has its own limits and drive settings.
            for ( int i{}; i < 6; ++i ) {
                const auto axis{ static_cast<JPH::SixDOFConstraintSettings::EAxis>( i ) };
                const auto motion{ i < 3 ? joint.GetTranslationMotion()[i] : joint.GetRotationMotion()[i - 3] };

                if ( motion == JointAxisMotion::eFixed ) {
                    s.MakeFixedAxis( axis );
                }
                else if ( motion == JointAxisMotion::eFree ) {
                    s.MakeFreeAxis( axis );
                }
                else {
                    const float minimum{ i < 3 ? joint.GetMinTranslation()[i] : joint.GetMinRotation()[i - 3] };
                    const float maximum{ i < 3 ? joint.GetMaxTranslation()[i] : joint.GetMaxRotation()[i - 3] };
                    CheckLimits( minimum, maximum );

                    if ( minimum > 0 || maximum < 0 || ( i >= 3 && ( minimum < -JPH::JPH_PI || maximum > JPH::JPH_PI ) ) ) {
                        MKT_THROW_RUNTIME_ERROR( "6DOF limits must include zero; rotation limits must lie in [-pi, pi]." );
                    }

                    s.SetLimitedAxis( axis, minimum, maximum );
                }

                s.mMotorSettings[i] = Motor( motors[i], i >= 3 );
                ( i < 3 ? position : rotation ).SetComponent( i % 3, motors[i].mTargetPosition );
                ( i < 3 ? velocity : angular ).SetComponent( i % 3, motors[i].mTargetVelocity );
            }

            JPH::Ref<JPH::SixDOFConstraint> c{ static_cast<JPH::SixDOFConstraint *>( s.Create( a, b ) ) };

            for ( int i{}; i < 6; ++i ) {
                c->SetMotorState( static_cast<JPH::SixDOFConstraint::EAxis>( i ), MotorState( motors[i].mMode ) );
            }

            c->SetTargetPositionCS( position );
            c->SetTargetOrientationCS( JPH::Quat::sEulerAngles( rotation ) );
            c->SetTargetVelocityCS( velocity );
            c->SetTargetAngularVelocityCS( angular );

            return c.GetPtr();
        }
        else if constexpr ( std::is_same_v<T, PathJointComponent> ) {
            if ( joint.GetControlPoints().size() < 2 || !b.IsDynamic() ) {
                MKT_THROW_RUNTIME_ERROR( "A path needs at least two points and a dynamic body B." );
            }

            JPH::Ref<JPH::PathConstraintPathHermite> path{ new JPH::PathConstraintPathHermite{} };
            path->SetIsLooping( joint.IsLooping() );

            for ( const auto &point: joint.GetControlPoints() ) {
                if ( glm::length2( point.mTangent ) < .0001f || glm::length2( glm::cross( point.mTangent, point.mNormal ) ) < .0001f ) {
                    MKT_THROW_RUNTIME_ERROR( "Path tangent and normal must form a valid frame." );
                }

                path->AddPoint( Vec( point.mPosition ), Vec( point.mTangent ), Vec( point.mNormal ).Normalized() );
            }

            if ( joint.GetInitialFraction() < 0 || joint.GetInitialFraction() > path->GetPathMaxFraction() ) {
                MKT_THROW_RUNTIME_ERROR( "Path fraction is outside the spline." );
            }

            JPH::PathConstraintSettings s{};
            s.mPath = path;
            s.mPathPosition = Vec( joint.GetAnchorA() );
            s.mPathRotation = Quat( joint.GetRotationA() );
            s.mPathFraction = joint.GetInitialFraction();
            s.mMaxFrictionForce = joint.GetMaxFrictionForce();
            s.mPositionMotorSettings = Motor( joint.GetMotor() );

            JPH::Ref<JPH::PathConstraint> c{ static_cast<JPH::PathConstraint *>( s.Create( a, b ) ) };
            c->SetPositionMotorState( MotorState( joint.GetMotor().mMode ) );
            c->SetTargetVelocity( joint.GetMotor().mTargetVelocity );
            c->SetTargetPathFraction( joint.GetMotor().mTargetPosition );

            return c.GetPtr();
        }
        else if constexpr ( std::is_same_v<T, PulleyJointComponent> ) {
            CheckLimits( joint.GetMinLength(), joint.GetMaxLength() );

            if ( joint.GetRatio() <= 0 ) {
                MKT_THROW_RUNTIME_ERROR( "Pulley ratio must be positive." );
            }

            JPH::PulleyConstraintSettings s{};
            s.mBodyPoint1 = fa.mPoint;
            s.mBodyPoint2 = fb.mPoint;
            s.mFixedPoint1 = JPH::RVec3{ Vec( joint.GetFixedPointA() ) };
            s.mFixedPoint2 = JPH::RVec3{ Vec( joint.GetFixedPointB() ) };
            s.mRatio = joint.GetRatio();
            s.mMinLength = joint.GetMinLength();
            s.mMaxLength = joint.GetMaxLength();

            return s.Create( a, b );
        }
        else if constexpr ( std::is_same_v<T, GearJointComponent> ) {
            if ( !dependencyA || !dependencyB || dependencyA->GetSubType() != JPH::EConstraintSubType::Hinge || dependencyB->GetSubType() != JPH::EConstraintSubType::Hinge || joint.GetRatio() == 0 ) {
                MKT_THROW_RUNTIME_ERROR( "Gear requires two live hinges and a nonzero ratio." );
            }

            JPH::GearConstraintSettings s{};
            s.mHingeAxis1 = fa.X();
            s.mHingeAxis2 = fb.X();
            s.mRatio = joint.GetRatio();

            JPH::Ref<JPH::GearConstraint> c{ static_cast<JPH::GearConstraint *>( s.Create( a, b ) ) };
            c->SetConstraints( dependencyA, dependencyB );

            return c.GetPtr();
        }
        else if constexpr ( std::is_same_v<T, RackAndPinionJointComponent> ) {
            if ( !dependencyA || !dependencyB || dependencyA->GetSubType() != JPH::EConstraintSubType::Hinge || dependencyB->GetSubType() != JPH::EConstraintSubType::Slider || joint.GetRatio() == 0 ) {
                MKT_THROW_RUNTIME_ERROR( "Rack and pinion requires a live hinge, slider and a nonzero ratio." );
            }

            JPH::RackAndPinionConstraintSettings s{};
            s.mHingeAxis = fa.X();
            s.mSliderAxis = fb.X();
            s.mRatio = joint.GetRatio();

            JPH::Ref<JPH::RackAndPinionConstraint> c{ static_cast<JPH::RackAndPinionConstraint *>( s.Create( a, b ) ) };
            c->SetConstraints( dependencyA, dependencyB );

            return c.GetPtr();
        }
    }


    JoltJointSimulation::JoltJointSimulation( JoltPhysicsWorld &world )
        : mWorld{ world } {
    }

    JoltJointSimulation::~JoltJointSimulation() {
        // Gears and racks borrow their hinges and sliders: remove every constraint first.
        for ( const auto &[id, chain]: mChains ) {
            for ( const auto &link: chain.mLinks ) {
                mWorld.GetSystem().RemoveConstraint( link );
            }
        }

        for ( const auto &[id, constraint]: mJoints ) {
            mWorld.GetSystem().RemoveConstraint( constraint );
        }
    }

    auto JoltJointSimulation::CreateJoint( const PhysicsJointDescription &description, eastl::string &error ) -> PhysicsJointID {
        MKT_BEGIN_PROFILER();
        error.clear();

        auto *a{ mWorld.GetBody( description.mActorA ) };

        // Body B left unset is the world: its anchor is an absolute world point.
        auto *b{ description.mActorB.IsValid() ? mWorld.GetBody( description.mActorB ) : &JPH::Body::sFixedToWorld };

        if ( !a || !b ) {
            error = "Joint body is missing.";
            return {};
        }

        const auto dependency = [this]( const PhysicsJointID joint ) -> JPH::Constraint * {
            const auto found{ mJoints.find( joint.mValue ) };
            return found == mJoints.end() ? nullptr : found->second.GetPtr();
        };

        JPH::Ref<JPH::TwoBodyConstraint> constraint{};

        try {
            eastl::visit( [&]( const auto *settings ) {
                constraint = jolt::CreateJoint( *settings, *a, *b, dependency( description.mDependencyA ), dependency( description.mDependencyB ) );
            }, description.mSettings );
        } catch ( const std::exception &exception ) {
            error = exception.what();
            return {};
        }

        if ( !constraint ) {
            error = "Joint could not be created.";
            return {};
        }

        mWorld.GetSystem().AddConstraint( constraint );

        for ( auto *body: { a, b } ) {
            if ( body->IsDynamic() ) {
                mWorld.GetBodyInterface().ActivateBody( body->GetID() );
            }
        }

        const PhysicsJointID id{ mNextID++ };
        mJoints.emplace( id.mValue, eastl::move( constraint ) );

        return id;
    }

    auto JoltJointSimulation::UpdateJoint( const PhysicsJointID joint, const PhysicsJointSettings &settings ) -> bool {
        const auto found{ mJoints.find( joint.mValue ) };

        if ( found == mJoints.end() ) {
            return false;
        }

        auto &constraint{ *found->second };
        bool updated{};

        const auto configure = [&]<typename Constraint>( const auto &source, const JPH::EConstraintSubType type, Constraint *target ) {
            if ( constraint.GetSubType() == type ) {
                Configure( source, *target );
                updated = true;
            }
        };

        // Invalid settings leave the joint to CreateJoint, which reports what is wrong.
        try {
            eastl::visit( [&]<typename T>( const T *source ) {
                if constexpr ( std::is_same_v<T, DistanceJointComponent> ) {
                    configure( *source, JPH::EConstraintSubType::Distance, static_cast<JPH::DistanceConstraint *>( &constraint ) );
                }
                else if constexpr ( std::is_same_v<T, HingeJointComponent> ) {
                    configure( *source, JPH::EConstraintSubType::Hinge, static_cast<JPH::HingeConstraint *>( &constraint ) );
                }
                else if constexpr ( std::is_same_v<T, SliderJointComponent> ) {
                    configure( *source, JPH::EConstraintSubType::Slider, static_cast<JPH::SliderConstraint *>( &constraint ) );
                }
            }, settings );
        } catch ( const std::exception & ) {
            return false;
        }

        if ( updated ) {
            for ( auto *body: { constraint.GetBody1(), constraint.GetBody2() } ) {
                if ( body && body->IsDynamic() ) {
                    mWorld.GetBodyInterface().ActivateBody( body->GetID() );
                }
            }
        }

        return updated;
    }

    auto JoltJointSimulation::ReadJoint( const PhysicsJointID joint, core::f32 &position ) const -> bool {
        const auto found{ mJoints.find( joint.mValue ) };

        if ( found == mJoints.end() ) {
            return false;
        }

        const auto &constraint{ *found->second };

        switch ( constraint.GetSubType() ) {
            case JPH::EConstraintSubType::Hinge:
                position = static_cast<const JPH::HingeConstraint &>( constraint ).GetCurrentAngle();
                return true;
            case JPH::EConstraintSubType::Slider:
                position = static_cast<const JPH::SliderConstraint &>( constraint ).GetCurrentPosition();
                return true;
            case JPH::EConstraintSubType::Distance: {
                // The constraint keeps its anchors relative to the bodies' centres of mass.
                const auto a{ constraint.GetBody1()->GetCenterOfMassTransform() * constraint.GetConstraintToBody1Matrix().GetTranslation() };
                const auto b{ constraint.GetBody2()->GetCenterOfMassTransform() * constraint.GetConstraintToBody2Matrix().GetTranslation() };
                position = static_cast<core::f32>( ( b - a ).Length() );
                return true;
            }
            default:
                return false;
        }
    }

    // A constraint keeps the impulse it applied in the last step, in newton seconds.
    auto JoltJointSimulation::ReadJointForce( const PhysicsJointID joint, const core::f32 step ) const -> core::f32 {
        const auto found{ mJoints.find( joint.mValue ) };

        if ( found == mJoints.end() || step <= 0.0f ) {
            return 0.0f;
        }

        const auto &constraint{ *found->second };
        core::f32 impulse{};

        // Along the free axis of a slider or path only its limits hold.
        switch ( constraint.GetSubType() ) {
            case JPH::EConstraintSubType::Fixed:
                impulse = static_cast<const JPH::FixedConstraint &>( constraint ).GetTotalLambdaPosition().Length();
                break;
            case JPH::EConstraintSubType::Point:
                impulse = static_cast<const JPH::PointConstraint &>( constraint ).GetTotalLambdaPosition().Length();
                break;
            case JPH::EConstraintSubType::Hinge:
                impulse = static_cast<const JPH::HingeConstraint &>( constraint ).GetTotalLambdaPosition().Length();
                break;
            case JPH::EConstraintSubType::Cone:
                impulse = static_cast<const JPH::ConeConstraint &>( constraint ).GetTotalLambdaPosition().Length();
                break;
            case JPH::EConstraintSubType::SwingTwist:
                impulse = static_cast<const JPH::SwingTwistConstraint &>( constraint ).GetTotalLambdaPosition().Length();
                break;
            case JPH::EConstraintSubType::SixDOF:
                impulse = static_cast<const JPH::SixDOFConstraint &>( constraint ).GetTotalLambdaPosition().Length();
                break;
            case JPH::EConstraintSubType::Distance:
                impulse = glm::abs( static_cast<const JPH::DistanceConstraint &>( constraint ).GetTotalLambdaPosition() );
                break;
            case JPH::EConstraintSubType::Pulley:
                impulse = glm::abs( static_cast<const JPH::PulleyConstraint &>( constraint ).GetTotalLambdaPosition() );
                break;
            case JPH::EConstraintSubType::Slider: {
                const auto &slider{ static_cast<const JPH::SliderConstraint &>( constraint ) };
                impulse = glm::length( core::float2{ slider.GetTotalLambdaPosition().Length(), slider.GetTotalLambdaPositionLimits() } );
                break;
            }
            case JPH::EConstraintSubType::Path: {
                const auto &path{ static_cast<const JPH::PathConstraint &>( constraint ) };
                impulse = glm::length( core::float2{ path.GetTotalLambdaPosition().Length(), path.GetTotalLambdaPositionLimits() } );
                break;
            }
            case JPH::EConstraintSubType::Gear:
                impulse = glm::abs( static_cast<const JPH::GearConstraint &>( constraint ).GetTotalLambda() );
                break;
            case JPH::EConstraintSubType::RackAndPinion:
                impulse = glm::abs( static_cast<const JPH::RackAndPinionConstraint &>( constraint ).GetTotalLambda() );
                break;
            default:
                break;
        }

        return impulse * static_cast<core::f32>( kCollisionSteps ) / step;
    }

    auto JoltJointSimulation::DestroyJoint( const PhysicsJointID joint ) -> void {
        const auto found{ mJoints.find( joint.mValue ) };

        if ( found == mJoints.end() ) {
            return;
        }

        auto &constraint{ *found->second };
        mWorld.GetSystem().RemoveConstraint( &constraint );

        // Jolt does not wake bodies when a constraint is detached.
        for ( auto *body: { constraint.GetBody1(), constraint.GetBody2() } ) {
            if ( body && body->IsDynamic() ) {
                mWorld.GetBodyInterface().ActivateBody( body->GetID() );
            }
        }

        mJoints.erase( found );
    }

    auto JoltJointSimulation::CreateChain( eastl::span<const PhysicsChainLink> links, const core::u64 group ) -> PhysicsChainID {
        MKT_BEGIN_PROFILER();

        if ( links.size() < 2 ) {
            return {};
        }

        ChainRecord chain{};
        JPH::Ref<JPH::GroupFilterTable> filter{ new JPH::GroupFilterTable{ static_cast<JPH::uint>( links.size() ) } };

        for ( core::u32 index{}; index + 1 < links.size(); ++index ) {
            filter->DisableCollision( index, index + 1 );
        }

        JPH::Body *previous{};

        for ( core::u32 index{}; index < links.size(); ++index ) {
            auto *body{ mWorld.GetBody( links[index].mActor ) };

            if ( !body ) {
                continue;
            }

            body->SetCollisionGroup( JPH::CollisionGroup{ filter, static_cast<JPH::CollisionGroup::GroupID>( group ), index } );
            chain.mSegments.push_back( body->GetID() );

            if ( previous ) {
                // Jolt's VehicleTest::CreateBridge uses two distance links per seam. Zero rest
                // length joins the matching deck corners while allowing the planks to flex.
                const auto &a{ links[index - 1].mHalfExtents };
                const auto &b{ links[index].mHalfExtents };

                for ( const float side: { -1.0f, 1.0f } ) {
                    JPH::DistanceConstraintSettings link{};
                    link.mPoint1 = previous->GetWorldTransform() * JPH::Vec3{ side * a.x, 0, a.z };
                    link.mPoint2 = body->GetWorldTransform() * JPH::Vec3{ side * b.x, 0, -b.z };
                    link.mMinDistance = 0.0f;
                    link.mMaxDistance = 0.0f;

                    JPH::Ref<JPH::Constraint> constraint{ link.Create( *previous, *body ) };
                    mWorld.GetSystem().AddConstraint( constraint );
                    chain.mLinks.push_back( constraint );
                }
            }

            previous = body;
        }

        const PhysicsChainID id{ mNextID++ };
        mChains.emplace( id.mValue, eastl::move( chain ) );

        return id;
    }

    auto JoltJointSimulation::DestroyChain( const PhysicsChainID chain ) -> void {
        const auto found{ mChains.find( chain.mValue ) };

        if ( found == mChains.end() ) {
            return;
        }

        // Links borrow the segments: remove every link, then restore the normal collision group.
        for ( const auto &link: found->second.mLinks ) {
            mWorld.GetSystem().RemoveConstraint( link );
        }

        for ( const auto &id: found->second.mSegments ) {
            if ( auto *body{ mWorld.GetBody( JoltPhysicsWorld::ToActorID( id ) ) } ) {
                body->SetCollisionGroup( JPH::CollisionGroup{} );
            }
        }

        mChains.erase( found );
    }
}// namespace mikoto::physics::jolt
