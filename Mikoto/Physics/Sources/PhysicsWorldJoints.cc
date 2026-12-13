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

#include <Physics/PhysicsWorldInternal.hh>

namespace mikoto::physics {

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

    template<typename T>
    static auto CreateJoint( const T &joint, JPH::Body &a, JPH::Body &b, JPH::Constraint *dependencyA, JPH::Constraint *dependencyB ) -> JPH::Ref<JPH::TwoBodyConstraint> {
        // The settings/drive calls below follow the corresponding Samples/Tests/Constraints/*Test.cpp.
        // https://github.com/jrouwe/JoltPhysics/tree/e77f175595e64cb44218cc9d9d56fc365ad0e36a/Samples/Tests/Constraints
        const auto fa{ Frame( a, joint.GetAnchorA(), joint.GetRotationA() ) };
        const auto fb{ Frame( b, joint.GetAnchorB(), joint.GetRotationB() ) };

        if constexpr ( std::is_same_v<T, DistanceJointComponent> ) {
            CheckLimits( joint.GetMinDistance(), joint.GetMaxDistance() );

            if ( joint.GetMinDistance() < 0 ) {
                MKT_THROW_RUNTIME_ERROR( "Distance must be nonnegative." );
            }

            JPH::DistanceConstraintSettings s{};
            s.mPoint1 = fa.mPoint;
            s.mPoint2 = fb.mPoint;
            s.mMinDistance = joint.GetMinDistance();
            s.mMaxDistance = joint.GetMaxDistance();
            s.mLimitsSpringSettings = Spring( joint.GetSpring() );

            return s.Create( a, b );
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
                s.mLimitsMin = joint.GetMinAngle();
                s.mLimitsMax = joint.GetMaxAngle();

                if ( s.mLimitsMin < -JPH::JPH_PI || s.mLimitsMax > JPH::JPH_PI ) {
                    MKT_THROW_RUNTIME_ERROR( "Hinge limits must lie in [-pi, pi]." );
                }
            }
            else {
                s.mAutoDetectPoint = false;
                s.mSliderAxis1 = fa.X();
                s.mSliderAxis2 = fb.X();
                s.mLimitsMin = joint.GetMinDistance();
                s.mLimitsMax = joint.GetMaxDistance();

                if ( s.mLimitsMin > 0 || s.mLimitsMax < 0 ) {
                    MKT_THROW_RUNTIME_ERROR( "Slider limits must include zero." );
                }
            }

            CheckLimits( s.mLimitsMin, s.mLimitsMax );
            s.mLimitsSpringSettings = Spring( joint.GetLimitSpring() );
            s.mMotorSettings = Motor( joint.GetMotor(), hinge );

            // Build the constraint before applying the runtime drive mode and targets.
            JPH::Ref<Constraint> c{ static_cast<Constraint *>( s.Create( a, b ) ) };
            c->SetMotorState( MotorState( joint.GetMotor().mMode ) );

            if constexpr ( hinge ) {
                c->SetTargetAngle( joint.GetMotor().mTargetPosition );
                c->SetTargetAngularVelocity( joint.GetMotor().mTargetVelocity );
            }
            else {
                c->SetTargetPosition( joint.GetMotor().mTargetPosition );
                c->SetTargetVelocity( joint.GetMotor().mTargetVelocity );
            }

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

    auto PhysicsWorld::RemoveBridges( entt::entity entity ) -> void {
        for ( auto it{ mBridges.begin() }; it != mBridges.end(); ) {
            auto &state{ it->second };

            if ( it->first != entity && eastl::find( state.mSegments.begin(), state.mSegments.end(), entity ) == state.mSegments.end() ) {
                ++it;
                continue;
            }

            // Constraints borrow bodies. Remove every link before any plank is
            // destroyed or recooked, and restore its normal collision group.
            for ( const auto &constraint: state.mConstraints ) {
                mSimulationInfo->mPhysicsSystem.RemoveConstraint( constraint );
            }

            for ( const auto segment: state.mSegments ) {
                const auto bodyState{ mEntityBodies.find( segment ) };

                if ( bodyState != mEntityBodies.end() ) {
                    if ( auto *body{ GetJoltBody( bodyState->second.mBodyID ) } ) {
                        body->SetCollisionGroup( JPH::CollisionGroup{} );
                    }
                }
            }

            it = mBridges.erase( it );
        }
    }

    auto PhysicsWorld::SynchronizeBridges() -> void {
        auto &registry{ mScene->GetRegistry() };
        ankerl::unordered_dense::map<entt::entity, eastl::vector<entt::entity>> groups{};

        for ( const auto [entity, segment, relation]: registry.view<scene::BridgeSegmentComponent, scene::RelationComponent>().each() ) {
            if ( !relation.HasParent() ) {
                continue;
            }

            auto *parent{ mScene->FindByID( *relation.GetParent() ) };
            const auto found{ mEntityBodies.find( entity ) };

            if ( !parent || found == mEntityBodies.end() || !found->second.mShapeValid ||
                 found->second.mDescription.mKind != ColliderShapeKind::eBox ) {
                continue;
            }

            groups[parent->Get()].push_back( entity );
        }

        for ( auto &[parent, segments]: groups ) {
            eastl::sort( segments.begin(), segments.end(), [&]( entt::entity a, entt::entity b ) {
                return registry.get<scene::BridgeSegmentComponent>( a ).mIndex < registry.get<scene::BridgeSegmentComponent>( b ).mIndex;
            } );
        }

        eastl::vector<entt::entity> stale{};

        for ( const auto &[parent, state]: mBridges ) {
            const auto group{ groups.find( parent ) };

            if ( group == groups.end() || group->second != state.mSegments ) {
                stale.push_back( parent );
            }
        }

        for ( const auto parent: stale ) {
            RemoveBridges( parent );
        }

        for ( const auto &[parent, segments]: groups ) {
            if ( segments.size() < 2 || mBridges.contains( parent ) ) {
                continue;
            }

            bool contiguous{ true };

            for ( core::u32 index{}; index < segments.size(); ++index ) {
                contiguous &= registry.get<scene::BridgeSegmentComponent>( segments[index] ).mIndex == index;
            }

            if ( !contiguous ) {
                continue;
            }

            BridgeState state{};
            state.mSegments = segments;
            JPH::Ref<JPH::GroupFilterTable> filter{ new JPH::GroupFilterTable{ static_cast<JPH::uint>( segments.size() ) } };

            for ( core::u32 index{}; index + 1 < segments.size(); ++index ) {
                filter->DisableCollision( index, index + 1 );
            }

            JPH::Body *previous{};

            for ( core::u32 index{}; index < segments.size(); ++index ) {
                const auto &bodyState{ mEntityBodies.at( segments[index] ) };
                auto *body{ GetJoltBody( bodyState.mBodyID ) };
                body->SetCollisionGroup( JPH::CollisionGroup{ filter, entt::to_integral( parent ), index } );

                if ( previous ) {
                    // Jolt's VehicleTest::CreateBridge uses two distance links
                    // per seam. Zero rest length joins the matching deck corners
                    // while allowing the planks to flex under the car.
                    const auto &previousShape{ mEntityBodies.at( segments[index - 1] ).mDescription };
                    const core::float3 a{ previousShape.mDimensions * glm::abs( previousShape.mScale ) };
                    const core::float3 b{ bodyState.mDescription.mDimensions * glm::abs( bodyState.mDescription.mScale ) };

                    for ( const float side: { -1.0f, 1.0f } ) {
                        JPH::DistanceConstraintSettings link{};
                        link.mPoint1 = previous->GetWorldTransform() * JPH::Vec3{ side * a.x, 0, a.z };
                        link.mPoint2 = body->GetWorldTransform() * JPH::Vec3{ side * b.x, 0, -b.z };
                        link.mMinDistance = 0.0f;
                        link.mMaxDistance = 0.0f;
                        JPH::Ref<JPH::Constraint> constraint{ link.Create( *previous, *body ) };
                        mSimulationInfo->mPhysicsSystem.AddConstraint( constraint );
                        state.mConstraints.push_back( constraint );
                    }
                }

                previous = body;
            }

            mBridges.emplace( parent, eastl::move( state ) );
        }
    }

    auto PhysicsWorld::RemoveJoint( entt::entity entity ) -> void {
        const auto found{ mJoints.find( entity ) };

        if ( found == mJoints.end() ) {
            return;
        }

        // Gear/rack constraints borrow their hinges/sliders; detach dependants first.
        eastl::vector<entt::entity> dependants{};

        for ( const auto &[owner, state]: mJoints ) {
            if ( owner != entity && found->second.mConstraint && ( state.mDependencyA.GetPtr() == static_cast<JPH::Constraint *>( found->second.mConstraint.GetPtr() ) || state.mDependencyB.GetPtr() == static_cast<JPH::Constraint *>( found->second.mConstraint.GetPtr() ) ) ) {
                dependants.push_back( owner );
            }
        }

        for ( auto owner: dependants ) {
            RemoveJoint( owner );
        }

        // Erasing another dense-map entry may move this one.
        auto &state{ mJoints.at( entity ) };

        if ( state.mConstraint ) {
            mSimulationInfo->mPhysicsSystem.RemoveConstraint( state.mConstraint );

            // Jolt does not wake bodies when a constraint is detached.
            for ( auto *body: { state.mBodyA, state.mBodyB } ) {
                if ( body && body->IsDynamic() ) {
                    mSimulationInfo->mBodyInterface->ActivateBody( body->GetID() );
                }
            }
        }

        mJoints.erase( entity );
    }

    auto PhysicsWorld::RemoveJoints( entt::entity body ) -> void {
        const auto found{ mEntityBodies.find( body ) };
        JPH::Body *native{ found == mEntityBodies.end() ? nullptr : GetJoltBody( found->second.mBodyID ) };
        eastl::vector<entt::entity> removed{};

        for ( const auto &[owner, state]: mJoints ) {
            if ( owner == body || ( native && ( state.mBodyA == native || state.mBodyB == native ) ) ) {
                removed.push_back( owner );
            }
        }

        for ( auto owner: removed ) {
            RemoveJoint( owner );
        }
    }

    auto PhysicsWorld::SynchronizeJoints() -> void {
        auto &registry{ mScene->GetRegistry() };
        std::set<entt::entity> present{};
        std::set<std::pair<core::u64, core::u64>> disabledPairs{};
        const auto dependency = [&]( core::u64 guid ) -> JPH::Constraint * {
            auto *entity{ mScene->FindByID( guid ) };

            if ( !entity ) {
                return nullptr;
            }

            const auto found{ mJoints.find( entity->Get() ) };

            return found == mJoints.end() ? nullptr : found->second.mConstraint.GetPtr();
        };

        // Hinges and sliders are visited before their gear/rack dependants.
        ForEachJointComponent( [&]<typename T>( const char *name ) {
            for ( auto [entity, joint]: registry.view<T>().each() ) {
                present.insert( entity );
                auto *a{ joint.GetBodyAEntityID() ? FindEntityBody( joint.GetBodyAEntityID() ) : nullptr };
                auto *b{ FindEntityBody( joint.GetBodyBEntityID() ) };
                JPH::Constraint *depA{}, *depB{};

                if constexpr ( std::is_same_v<T, GearJointComponent> ) {
                    depA = dependency( joint.GetHingeAEntityID() );
                    depB = dependency( joint.GetHingeBEntityID() );
                }

                if constexpr ( std::is_same_v<T, RackAndPinionJointComponent> ) {
                    depA = dependency( joint.GetHingeEntityID() );
                    depB = dependency( joint.GetSliderEntityID() );
                }

                auto it{ mJoints.find( entity ) };

                if ( it != mJoints.end() && ( it->second.mRevision != joint.GetRevision() || it->second.mType != entt::type_hash<T>::value() || it->second.mBodyA != a || it->second.mBodyB != b || it->second.mDependencyA.GetPtr() != depA || it->second.mDependencyB.GetPtr() != depB ) ) {
                    RemoveJoint( entity );
                    it = mJoints.end();
                }

                if ( !joint.IsEnabled() || !a || !b || a == b || ( !a->IsDynamic() && !b->IsDynamic() ) ) {
                    RemoveJoint( entity );
                    continue;
                }

                if ( it == mJoints.end() ) {
                    JointState state{};
                    state.mRevision = joint.GetRevision();
                    state.mType = entt::type_hash<T>::value();
                    state.mBodyA = a;
                    state.mBodyB = b;
                    state.mDependencyA = depA;
                    state.mDependencyB = depB;

                    try {
                        state.mConstraint = CreateJoint( joint, *a, *b, depA, depB );
                    } catch ( const std::exception &error ) {
                        state.mError = error.what();
                        MKT_CORE_LOGGER_WARN( "{} disabled: {}", name, error.what() );
                    }

                    it = mJoints.emplace( entity, eastl::move( state ) ).first;

                    if ( it->second.mConstraint ) {
                        mSimulationInfo->mPhysicsSystem.AddConstraint( it->second.mConstraint );

                        for ( auto *body: { a, b } ) {
                            if ( body->IsDynamic() ) {
                                mSimulationInfo->mBodyInterface->ActivateBody( body->GetID() );
                            }
                        }
                    }
                }

                if ( it->second.mConstraint && !joint.CanConnectedBodiesCollide() && joint.GetBodyBEntityID() ) {
                    disabledPairs.emplace( std::min( joint.GetBodyAEntityID(), joint.GetBodyBEntityID() ), std::max( joint.GetBodyAEntityID(), joint.GetBodyBEntityID() ) );
                }
            }
        } );
        eastl::vector<entt::entity> removed{};

        for ( const auto &[entity, state]: mJoints ) {
            if ( !present.contains( entity ) ) {
                removed.push_back( entity );
            }
        }

        for ( auto entity: removed ) {
            RemoveJoint( entity );
        }

        if ( mSimulationInfo->mContactListener.SetDisabledPairs( eastl::move( disabledPairs ) ) ) {
            for ( const auto &[entity, state]: mEntityBodies ) {
                if ( !state.mBodyID.IsInvalid() ) {
                    mSimulationInfo->mBodyInterface->InvalidateContactCache( state.mBodyID );
                }
            }
        }
    }
}// namespace mikoto::physics
