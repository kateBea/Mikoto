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

#include <Physics/Box3D/Box3DJoints.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

#include <type_traits>

#include <EASTL/numeric_limits.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Physics/Box3D/Box3DUtility.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // A rotation shorter than this ( squared ) turns nothing.
    static constexpr f32 kMinRotationLength2{ 1.0e-4f };

    // Limits reach this far around at most ( b3RevoluteJointDef::lowerAngle ).
    static constexpr f32 kLargestAngle{ 0.99f * glm::pi<f32>() };

    // A joint that turns less than this sideways, in radians, is a hinge.
    static constexpr f32 kHingeSide{ 0.15f };

    static constexpr f32 kNoForceLimit{ eastl::numeric_limits<f32>::max() };

    // Mikoto's joints turn about and slide along their frame's X axis. Box3D slides along X too, but
    // turns about Z: these take its Z axis to X, and to Y.
    static const quat kZToX{ glm::angleAxis( glm::half_pi<f32>(), float3{ 0.0f, 1.0f, 0.0f } ) };
    static const quat kZToY{ glm::angleAxis( -glm::half_pi<f32>(), float3{ 1.0f, 0.0f, 0.0f } ) };

    // The joints this backend builds; the rest keep PhysicsJointSettings' other alternatives.
    template<typename T>
    static constexpr bool kIsSupportedJoint{ std::is_same_v<T, scene::DistanceJointComponent> || std::is_same_v<T, scene::FixedJointComponent> ||
                                             std::is_same_v<T, scene::PointJointComponent> || std::is_same_v<T, scene::HingeJointComponent> ||
                                             std::is_same_v<T, scene::SliderJointComponent> || std::is_same_v<T, scene::ConeJointComponent> ||
                                             std::is_same_v<T, scene::SwingTwistJointComponent> };

    static auto Turn( const b3Transform &frame, const quat &rotation ) -> b3Transform {
        return { .p = frame.p, .q = ToBox3D( ToQuat( frame.q ) * rotation ) };
    }

    static auto Turn( b3JointDef base, const quat &rotation ) -> b3JointDef {
        base.localFrameA = Turn( base.localFrameA, rotation );
        base.localFrameB = Turn( base.localFrameB, rotation );
        return base;
    }

    // ---------------------------------------------------------------- What makes settings unusable

    static auto IsValidRotation( const quat &rotation ) -> bool {
        return glm::dot( rotation, rotation ) >= kMinRotationLength2;
    }

    static auto FindSpringError( const scene::JointSpringSettings &spring ) -> cstr {
        return spring.mFrequency < 0.0f || spring.mDamping < 0.0f ? "Joint spring frequency and damping must be nonnegative." : nullptr;
    }

    static auto FindMotorError( const scene::JointMotorSettings &motor ) -> cstr {
        return motor.mMaxForceOrTorque < 0.0f ? "Joint motor limit must be nonnegative." : FindSpringError( motor.mSpring );
    }

    static auto FindRangeError( const f32 minimum, const f32 maximum ) -> cstr {
        return minimum > maximum ? "Joint minimum must not exceed maximum." : nullptr;
    }

    static auto FindError( const scene::DistanceJointComponent &joint ) -> cstr {
        if ( joint.GetMinDistance() < 0.0f ) {
            return "Distance must be nonnegative.";
        }

        const auto *error{ FindRangeError( joint.GetMinDistance(), joint.GetMaxDistance() ) };
        return error ? error : FindSpringError( joint.GetSpring() );
    }

    static auto FindError( const scene::HingeJointComponent &joint ) -> cstr {
        const auto *error{ FindRangeError( joint.GetMinAngle(), joint.GetMaxAngle() ) };
        return error ? error : FindMotorError( joint.GetMotor() );
    }

    static auto FindError( const scene::SliderJointComponent &joint ) -> cstr {
        const auto *error{ FindRangeError( joint.GetMinDistance(), joint.GetMaxDistance() ) };
        return error ? error : FindMotorError( joint.GetMotor() );
    }

    static auto FindError( const scene::ConeJointComponent &joint ) -> cstr {
        return joint.GetHalfConeAngle() < 0.0f || joint.GetHalfConeAngle() > glm::pi<f32>() ? "Cone angle must lie in [0, pi]." : nullptr;
    }

    static auto FindError( const scene::SwingTwistJointComponent &joint ) -> cstr {
        if ( joint.GetNormalHalfConeAngle() < 0.0f || joint.GetPlaneHalfConeAngle() < 0.0f ) {
            return "Swing limits must be nonnegative.";
        }

        for ( const auto &motor: joint.GetMotors() ) {
            if ( motor.mMode != scene::JointMotorMode::eOff ) {
                return "Box3D has no motors for swing and twist.";
            }
        }

        return FindRangeError( joint.GetMinTwistAngle(), joint.GetMaxTwistAngle() );
    }

    /** What makes the settings unusable, or null. */
    template<typename T>
    static auto FindSettingsError( const T &joint ) -> cstr {
        if ( !IsValidRotation( joint.GetRotationA() ) || !IsValidRotation( joint.GetRotationB() ) ) {
            return "Joint rotation must be nonzero.";
        }

        if constexpr ( requires { FindError( joint ); } ) {
            return FindError( joint );
        }
        else {
            return nullptr;
        }
    }

    // ---------------------------------------------------------------- Limits, springs and motors, which a running joint takes too

    // The spring only takes the overshoot past the maximum, as Jolt's limit springs do: an elastic rope,
    // slack while shorter. With one length for both limits it is a plain spring.
    static auto Configure( const b3JointId id, const scene::DistanceJointComponent &joint ) -> void {
        const auto minimum{ joint.GetMinDistance() };
        const auto maximum{ joint.GetMaxDistance() };
        const auto &spring{ joint.GetSpring() };
        const bool isElastic{ spring.mFrequency > 0.0f };
        const bool isRange{ minimum < maximum };

        // Without a frequency the enabled spring has no force: the length is free between the limits,
        // and equal limits hold it fast.
        b3DistanceJoint_SetLength( id, maximum );
        b3DistanceJoint_EnableSpring( id, isRange || isElastic );
        b3DistanceJoint_SetSpringHertz( id, spring.mFrequency );
        b3DistanceJoint_SetSpringDampingRatio( id, spring.mDamping );
        b3DistanceJoint_SetSpringForceRange( id, -kNoForceLimit, isRange ? 0.0f : kNoForceLimit );
        b3DistanceJoint_SetLengthRange( id, minimum, isElastic ? B3_HUGE : maximum );
        b3DistanceJoint_EnableLimit( id, isRange );
    }

    static auto Configure( const b3JointId id, const scene::HingeJointComponent &joint ) -> void {
        const auto &motor{ joint.GetMotor() };
        const bool isFullTurn{ joint.GetMinAngle() <= -glm::pi<f32>() && joint.GetMaxAngle() >= glm::pi<f32>() };

        b3RevoluteJoint_SetLimits( id, glm::max( joint.GetMinAngle(), -kLargestAngle ), glm::min( joint.GetMaxAngle(), kLargestAngle ) );
        b3RevoluteJoint_EnableLimit( id, !isFullTurn );
        b3RevoluteJoint_SetMaxMotorTorque( id, motor.mMaxForceOrTorque );
        b3RevoluteJoint_SetMotorSpeed( id, motor.mTargetVelocity );
        b3RevoluteJoint_EnableMotor( id, motor.mMode == scene::JointMotorMode::eVelocity );

        // A position motor is Box3D's joint spring, pulling to the target.
        b3RevoluteJoint_SetTargetAngle( id, motor.mTargetPosition );
        b3RevoluteJoint_SetSpringHertz( id, motor.mSpring.mFrequency );
        b3RevoluteJoint_SetSpringDampingRatio( id, motor.mSpring.mDamping );
        b3RevoluteJoint_EnableSpring( id, motor.mMode == scene::JointMotorMode::ePosition );
    }

    static auto Configure( const b3JointId id, const scene::SliderJointComponent &joint ) -> void {
        const auto &motor{ joint.GetMotor() };
        b3PrismaticJoint_SetLimits( id, joint.GetMinDistance(), joint.GetMaxDistance() );
        b3PrismaticJoint_EnableLimit( id, true );
        b3PrismaticJoint_SetMaxMotorForce( id, motor.mMaxForceOrTorque );
        b3PrismaticJoint_SetMotorSpeed( id, motor.mTargetVelocity );
        b3PrismaticJoint_EnableMotor( id, motor.mMode == scene::JointMotorMode::eVelocity );
        b3PrismaticJoint_SetTargetTranslation( id, motor.mTargetPosition );
        b3PrismaticJoint_SetSpringHertz( id, motor.mSpring.mFrequency );
        b3PrismaticJoint_SetSpringDampingRatio( id, motor.mSpring.mDamping );
        b3PrismaticJoint_EnableSpring( id, motor.mMode == scene::JointMotorMode::ePosition );
    }

    /** The Box3D joint that settings with limits to change become. */
    template<typename T>
    static constexpr auto GetJointType() -> b3JointType {
        if constexpr ( std::is_same_v<T, scene::DistanceJointComponent> ) {
            return b3_distanceJoint;
        }
        else if constexpr ( std::is_same_v<T, scene::SliderJointComponent> ) {
            return b3_prismaticJoint;
        }
        else {
            return b3_revoluteJoint;
        }
    }

    // ---------------------------------------------------------------- Making joints

    static auto MakeFrame( const float3 &anchor, const quat &rotation ) -> b3Transform {
        return { .p = ToBox3D( anchor ), .q = ToBox3D( glm::normalize( rotation ) ) };
    }

    // Weld and slider joints want the body that moves as their second one. Swapped, a slider runs the other
    // way, so its axis is turned around: it reads as before.
    static auto PutMovingLast( b3JointDef base ) -> b3JointDef {
        static const quat kReverse{ glm::angleAxis( glm::pi<f32>(), float3{ 0.0f, 1.0f, 0.0f } ) };

        if ( b3Body_GetType( base.bodyIdA ) == b3_dynamicBody && b3Body_GetType( base.bodyIdB ) != b3_dynamicBody ) {
            eastl::swap( base.bodyIdA, base.bodyIdB );
            eastl::swap( base.localFrameA, base.localFrameB );
            return Turn( base, kReverse );
        }

        return base;
    }

    static auto CreateHinge( const b3WorldId world, const b3JointDef &base ) -> b3JointId {
        auto definition{ b3DefaultRevoluteJointDef() };
        definition.base = Turn( base, kZToX );
        return b3CreateRevoluteJoint( world, &definition );
    }

    static auto Create( const b3WorldId world, const b3JointDef &base, const scene::DistanceJointComponent &joint ) -> b3JointId {
        auto definition{ b3DefaultDistanceJointDef() };
        definition.base = base;
        const auto id{ b3CreateDistanceJoint( world, &definition ) };
        Configure( id, joint );
        return id;
    }

    static auto Create( const b3WorldId world, const b3JointDef &base, const scene::FixedJointComponent & ) -> b3JointId {
        auto definition{ b3DefaultWeldJointDef() };
        definition.base = PutMovingLast( base );
        return b3CreateWeldJoint( world, &definition );
    }

    static auto Create( const b3WorldId world, const b3JointDef &base, const scene::PointJointComponent & ) -> b3JointId {
        auto definition{ b3DefaultSphericalJointDef() };
        definition.base = base;
        return b3CreateSphericalJoint( world, &definition );
    }

    static auto Create( const b3WorldId world, const b3JointDef &base, const scene::HingeJointComponent &joint ) -> b3JointId {
        const auto id{ CreateHinge( world, base ) };
        Configure( id, joint );
        return id;
    }

    static auto Create( const b3WorldId world, const b3JointDef &base, const scene::SliderJointComponent &joint ) -> b3JointId {
        auto definition{ b3DefaultPrismaticJointDef() };
        definition.base = PutMovingLast( base );
        const auto id{ b3CreatePrismaticJoint( world, &definition ) };
        Configure( id, joint );
        return id;
    }

    static auto Create( const b3WorldId world, const b3JointDef &base, const scene::ConeJointComponent &joint ) -> b3JointId {
        auto definition{ b3DefaultSphericalJointDef() };
        definition.base = Turn( base, kZToX );
        definition.enableConeLimit = true;
        definition.coneAngle = joint.GetHalfConeAngle();
        return b3CreateSphericalJoint( world, &definition );
    }

    static auto Create( const b3WorldId world, const b3JointDef &base, const scene::SwingTwistJointComponent &joint ) -> b3JointId {
        // The angles are named after the axis they keep near, not after the one they turn about.
        return CreateBox3DSwingJoint( world, base, {
            .mSwing = joint.GetNormalHalfConeAngle(),
            .mSide = joint.GetPlaneHalfConeAngle(),
            .mMinTwist = joint.GetMinTwistAngle(),
            .mMaxTwist = joint.GetMaxTwistAngle(),
        } );
    }

    auto CreateBox3DSwingJoint( const b3WorldId world, const b3JointDef &base, const Box3DSwingLimits &limits ) -> b3JointId {
        // Only one of the two ways to swing is wide: a hinge about the axis it swings around.
        if ( glm::min( limits.mSwing, limits.mSide ) < kHingeSide ) {
            const bool swings{ limits.mSwing >= limits.mSide };
            const auto angle{ glm::min( glm::max( limits.mSwing, limits.mSide ), kLargestAngle ) };

            auto definition{ b3DefaultRevoluteJointDef() };
            definition.base = swings ? Turn( base, kZToY ) : base;
            definition.enableLimit = true;
            definition.lowerAngle = -angle;
            definition.upperAngle = angle;
            definition.enableMotor = limits.mFriction > 0.0f;
            definition.maxMotorTorque = limits.mFriction;
            return b3CreateRevoluteJoint( world, &definition );
        }

        auto definition{ b3DefaultSphericalJointDef() };
        definition.base = Turn( base, kZToX );
        definition.enableConeLimit = true;
        definition.coneAngle = glm::min( 0.5f * ( limits.mSwing + limits.mSide ), glm::pi<f32>() );
        definition.enableTwistLimit = true;
        definition.lowerTwistAngle = glm::max( limits.mMinTwist, -kLargestAngle );
        definition.upperTwistAngle = glm::min( limits.mMaxTwist, kLargestAngle );
        definition.enableMotor = limits.mFriction > 0.0f;
        definition.maxMotorTorque = limits.mFriction;
        return b3CreateSphericalJoint( world, &definition );
    }

    static auto FindJoint( const PhysicsJointID joint ) -> b3JointId {
        return joint.IsValid() ? b3LoadJointId( joint.mValue ) : b3_nullJointId;
    }

    static auto Destroy( const b3JointId joint ) -> void {
        // Destroying a body took its joints with it.
        if ( b3Joint_IsValid( joint ) ) {
            b3DestroyJoint( joint, true );
        }
    }

    Box3DJointSimulation::Box3DJointSimulation( const b3WorldId world )
        : mWorld{ world } {
        // At the origin, so a local anchor on it is the world point.
        const auto definition{ b3DefaultBodyDef() };
        mGround = b3CreateBody( mWorld, &definition );
    }

    auto Box3DJointSimulation::CreateJoint( const PhysicsJointDescription &description, eastl::string &error ) -> PhysicsJointID {
        MKT_BEGIN_PROFILER();
        error.clear();

        auto base{ b3DefaultWeldJointDef().base };
        base.bodyIdA = GetBodyOf( description.mActorA );
        base.bodyIdB = description.mActorB.IsValid() ? GetBodyOf( description.mActorB ) : mGround;

        if ( !b3Body_IsValid( base.bodyIdA ) || !b3Body_IsValid( base.bodyIdB ) ) {
            error = "Joint body is missing.";
            return {};
        }

        PhysicsJointID joint{};

        eastl::visit( [&]<typename T>( const T *settings ) {
            if constexpr ( kIsSupportedJoint<T> ) {
                if ( const auto *problem{ FindSettingsError( *settings ) } ) {
                    error = problem;
                    return;
                }

                base.localFrameA = MakeFrame( settings->GetAnchorA(), settings->GetRotationA() );
                base.localFrameB = MakeFrame( settings->GetAnchorB(), settings->GetRotationB() );
                base.collideConnected = settings->CanConnectedBodiesCollide();

                const auto created{ Create( mWorld, base, *settings ) };
                b3Joint_WakeBodies( created );
                joint = PhysicsJointID{ b3StoreJointId( created ) };
            }
            else {
                error = "Box3D has no joint of this kind.";
            }
        }, description.mSettings );

        return joint;
    }

    auto Box3DJointSimulation::UpdateJoint( const PhysicsJointID joint, const PhysicsJointSettings &settings ) -> bool {
        const auto id{ FindJoint( joint ) };

        if ( !b3Joint_IsValid( id ) ) {
            return false;
        }

        bool updated{};

        eastl::visit( [&]<typename T>( const T *source ) {
            if constexpr ( requires { Configure( id, *source ); } ) {
                if ( b3Joint_GetType( id ) == GetJointType<T>() && !FindSettingsError( *source ) ) {
                    Configure( id, *source );
                    b3Joint_WakeBodies( id );
                    updated = true;
                }
            }
        }, settings );

        return updated;
    }

    auto Box3DJointSimulation::ReadJoint( const PhysicsJointID joint, f32 &position ) const -> bool {
        const auto id{ FindJoint( joint ) };

        if ( !b3Joint_IsValid( id ) ) {
            return false;
        }

        switch ( b3Joint_GetType( id ) ) {
            case b3_distanceJoint:
                position = b3DistanceJoint_GetCurrentLength( id );
                return true;
            case b3_revoluteJoint:
                position = b3RevoluteJoint_GetAngle( id );
                return true;
            case b3_prismaticJoint:
                position = b3PrismaticJoint_GetTranslation( id );
                return true;
            default:
                return false;
        }
    }

    auto Box3DJointSimulation::ReadJointForce( const PhysicsJointID joint, f32 ) const -> f32 {
        const auto id{ FindJoint( joint ) };
        return b3Joint_IsValid( id ) ? b3Length( b3Joint_GetConstraintForce( id ) ) : 0.0f;
    }

    auto Box3DJointSimulation::DestroyJoint( const PhysicsJointID joint ) -> void {
        Destroy( FindJoint( joint ) );
    }

    // Each seam is a hinge across the bridge, between the planks' facing edges.
    auto Box3DJointSimulation::CreateChain( const eastl::span<const PhysicsChainLink> links, u64 ) -> PhysicsChainID {
        MKT_BEGIN_PROFILER();

        if ( links.size() < 2 ) {
            return {};
        }

        eastl::vector<b3JointId> joints{};
        joints.reserve( links.size() - 1 );

        for ( usize index{ 1 }; index < links.size(); ++index ) {
            const auto &previous{ links[index - 1] };
            const auto &next{ links[index] };

            auto base{ b3DefaultWeldJointDef().base };
            base.bodyIdA = GetBodyOf( previous.mActor );
            base.bodyIdB = GetBodyOf( next.mActor );
            base.localFrameA.p = { 0.0f, 0.0f, previous.mHalfExtents.z };
            base.localFrameB.p = { 0.0f, 0.0f, -next.mHalfExtents.z };

            if ( b3Body_IsValid( base.bodyIdA ) && b3Body_IsValid( base.bodyIdB ) ) {
                joints.push_back( CreateHinge( mWorld, base ) );
            }
        }

        const PhysicsChainID chain{ mNextChain++ };
        mChains.emplace( chain.mValue, eastl::move( joints ) );
        return chain;
    }

    auto Box3DJointSimulation::DestroyChain( const PhysicsChainID chain ) -> void {
        const auto found{ mChains.find( chain.mValue ) };

        if ( found == mChains.end() ) {
            return;
        }

        for ( const auto joint: found->second ) {
            Destroy( joint );
        }

        mChains.erase( found );
    }
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D
