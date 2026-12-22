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

#include <Physics/Box2D/Box2DJoints.hh>

#if defined( MIKOTO_ENABLE_BOX2D )

#include <limits>
#include <type_traits>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Physics/Box2D/Box2DShape.hh>

namespace mikoto::physics {

    // A rotation shorter than this ( squared ) turns nothing.
    static constexpr core::f32 kMinRotationLength2{ 1.0e-4f };

    // A slider axis must keep at least this much of its length on the XY plane.
    static constexpr core::f32 kMinPlanarAxisLength{ 0.1f };

    // The joints this backend builds; the rest keep PhysicsJointSettings' other alternatives.
    template<typename T>
    static constexpr bool kIsSupportedJoint{ std::is_same_v<T, scene::DistanceJointComponent> || std::is_same_v<T, scene::FixedJointComponent> ||
                                             std::is_same_v<T, scene::PointJointComponent> || std::is_same_v<T, scene::HingeJointComponent> ||
                                             std::is_same_v<T, scene::SliderJointComponent> };

    static auto IsValidRotation( const core::quat &rotation ) -> bool {
        return glm::dot( rotation, rotation ) >= kMinRotationLength2;
    }

    /** The turn about Z of a joint's frame. Read from X, or from Y when the frame points X out of
     * the plane, as a hinge authored for 3D does.
     */
    static auto GetFrameAngle( const core::quat &rotation ) -> core::f32 {
        const auto orientation{ glm::normalize( rotation ) };
        const auto x{ core::float2{ orientation * core::float3{ 1.0f, 0.0f, 0.0f } } };
        const auto y{ core::float2{ orientation * core::float3{ 0.0f, 1.0f, 0.0f } } };

        // Y is X turned a quarter: ( -sin, cos ).
        return glm::dot( x, x ) >= glm::dot( y, y ) ? glm::atan( x.y, x.x ) : glm::atan( -y.x, y.y );
    }

    static auto MakeFrame( const core::float3 &anchor, const core::quat &rotation ) -> b2Transform {
        return { .p = { anchor.x, anchor.y }, .q = b2MakeRot( GetFrameAngle( rotation ) ) };
    }

    static auto FindSpringError( const scene::JointSpringSettings &spring ) -> core::cstr {
        return spring.mFrequency < 0.0f || spring.mDamping < 0.0f ? "Joint spring frequency and damping must be nonnegative." : nullptr;
    }

    static auto FindMotorError( const scene::JointMotorSettings &motor ) -> core::cstr {
        return motor.mMaxForceOrTorque < 0.0f ? "Joint motor limit must be nonnegative." : FindSpringError( motor.mSpring );
    }

    /** What makes the settings unusable, or null. */
    template<typename T>
    static auto FindSettingsError( const T &joint ) -> core::cstr {
        if ( !IsValidRotation( joint.GetRotationA() ) || !IsValidRotation( joint.GetRotationB() ) ) {
            return "Joint rotation must be nonzero.";
        }

        if constexpr ( std::is_same_v<T, scene::DistanceJointComponent> ) {
            if ( joint.GetMinDistance() < 0.0f ) {
                return "Distance must be nonnegative.";
            }

            if ( joint.GetMinDistance() > joint.GetMaxDistance() ) {
                return "Joint minimum must not exceed maximum.";
            }

            return FindSpringError( joint.GetSpring() );
        }
        else if constexpr ( std::is_same_v<T, scene::HingeJointComponent> ) {
            if ( joint.GetMinAngle() > joint.GetMaxAngle() ) {
                return "Joint minimum must not exceed maximum.";
            }

            return FindMotorError( joint.GetMotor() );
        }
        else if constexpr ( std::is_same_v<T, scene::SliderJointComponent> ) {
            if ( joint.GetMinDistance() > joint.GetMaxDistance() ) {
                return "Joint minimum must not exceed maximum.";
            }

            const auto axis{ glm::normalize( joint.GetRotationA() ) * core::float3{ 1.0f, 0.0f, 0.0f } };

            if ( glm::length( core::float2{ axis } ) < kMinPlanarAxisLength ) {
                return "A 2D slider must move in the XY plane: its frame's X axis points out of it.";
            }

            return FindMotorError( joint.GetMotor() );
        }
        else {
            return nullptr;
        }
    }

    // The spring only takes the overshoot past the maximum, as Jolt's limit springs do: an
    // elastic rope, slack while shorter. With one length for both limits it is a plain spring.
    static auto Configure( const b2JointId id, const scene::DistanceJointComponent &joint ) -> void {
        constexpr core::f32 kNoForceLimit{ std::numeric_limits<core::f32>::max() };

        const auto minimum{ joint.GetMinDistance() };
        const auto maximum{ joint.GetMaxDistance() };
        const auto &spring{ joint.GetSpring() };
        const bool elastic{ spring.mFrequency > 0.0f };
        const bool isRange{ minimum < maximum };

        // Without a frequency the enabled spring has no force: the length is free between the
        // limits, and Box2D makes equal limits rigid.
        b2DistanceJoint_SetRestLength( id, maximum );
        b2DistanceJoint_EnableSpring( id, true );
        b2DistanceJoint_SetSpringHertz( id, spring.mFrequency );
        b2DistanceJoint_SetSpringDampingRatio( id, spring.mDamping );
        b2DistanceJoint_SetSpringForceRange( id, -kNoForceLimit, isRange ? 0.0f : kNoForceLimit );

        b2DistanceJoint_SetLimits( id, minimum, elastic ? kNoForceLimit : maximum );
        b2DistanceJoint_EnableLimit( id, isRange || !elastic );
    }

    static auto Configure( const b2JointId id, const scene::HingeJointComponent &joint ) -> void {
        const auto &motor{ joint.GetMotor() };
        const bool isFullTurn{ joint.GetMinAngle() <= -glm::pi<core::f32>() && joint.GetMaxAngle() >= glm::pi<core::f32>() };

        b2RevoluteJoint_SetLimits( id, joint.GetMinAngle(), joint.GetMaxAngle() );
        b2RevoluteJoint_EnableLimit( id, !isFullTurn );

        b2RevoluteJoint_SetMaxMotorTorque( id, motor.mMaxForceOrTorque );
        b2RevoluteJoint_SetTargetMotorSpeed( id, motor.mTargetVelocity );
        b2RevoluteJoint_EnableMotor( id, motor.mMode == scene::JointMotorMode::eVelocity );

        // A position motor is Box2D's joint spring, pulling to the target.
        b2RevoluteJoint_SetTargetAngle( id, motor.mTargetPosition );
        b2RevoluteJoint_SetSpringHertz( id, motor.mSpring.mFrequency );
        b2RevoluteJoint_SetSpringDampingRatio( id, motor.mSpring.mDamping );
        b2RevoluteJoint_EnableSpring( id, motor.mMode == scene::JointMotorMode::ePosition );
    }

    static auto Configure( const b2JointId id, const scene::SliderJointComponent &joint ) -> void {
        const auto &motor{ joint.GetMotor() };

        b2PrismaticJoint_SetLimits( id, joint.GetMinDistance(), joint.GetMaxDistance() );
        b2PrismaticJoint_EnableLimit( id, true );

        b2PrismaticJoint_SetMaxMotorForce( id, motor.mMaxForceOrTorque );
        b2PrismaticJoint_SetTargetMotorSpeed( id, motor.mTargetVelocity );
        b2PrismaticJoint_EnableMotor( id, motor.mMode == scene::JointMotorMode::eVelocity );

        b2PrismaticJoint_SetTargetTranslation( id, motor.mTargetPosition );
        b2PrismaticJoint_SetSpringHertz( id, motor.mSpring.mFrequency );
        b2PrismaticJoint_SetSpringDampingRatio( id, motor.mSpring.mDamping );
        b2PrismaticJoint_EnableSpring( id, motor.mMode == scene::JointMotorMode::ePosition );
    }

    /** The Box2D joint type the settings make. */
    template<typename T>
    static constexpr auto GetJointType() -> b2JointType {
        if constexpr ( std::is_same_v<T, scene::DistanceJointComponent> ) {
            return b2_distanceJoint;
        }
        else if constexpr ( std::is_same_v<T, scene::FixedJointComponent> ) {
            return b2_weldJoint;
        }
        else if constexpr ( std::is_same_v<T, scene::SliderJointComponent> ) {
            return b2_prismaticJoint;
        }
        else {
            return b2_revoluteJoint;
        }
    }

    template<typename T>
    static auto Create( const b2WorldId world, const b2BodyId a, const b2BodyId b, const T &joint ) -> b2JointId {
        const auto attach = [&]( auto definition ) {
            definition.base.bodyIdA = a;
            definition.base.bodyIdB = b;
            definition.base.localFrameA = MakeFrame( joint.GetAnchorA(), joint.GetRotationA() );
            definition.base.localFrameB = MakeFrame( joint.GetAnchorB(), joint.GetRotationB() );
            definition.base.collideConnected = joint.CanConnectedBodiesCollide();
            return definition;
        };

        if constexpr ( GetJointType<T>() == b2_distanceJoint ) {
            const auto definition{ attach( b2DefaultDistanceJointDef() ) };
            return b2CreateDistanceJoint( world, &definition );
        }
        else if constexpr ( GetJointType<T>() == b2_weldJoint ) {
            const auto definition{ attach( b2DefaultWeldJointDef() ) };
            return b2CreateWeldJoint( world, &definition );
        }
        else if constexpr ( GetJointType<T>() == b2_prismaticJoint ) {
            const auto definition{ attach( b2DefaultPrismaticJointDef() ) };
            return b2CreatePrismaticJoint( world, &definition );
        }
        else {
            const auto definition{ attach( b2DefaultRevoluteJointDef() ) };
            return b2CreateRevoluteJoint( world, &definition );
        }
    }

    static auto Destroy( const b2JointId joint ) -> void {
        // Destroying a body took its joints with it.
        if ( b2Joint_IsValid( joint ) ) {
            b2Joint_WakeBodies( joint );
            b2DestroyJoint( joint );
        }
    }

    Box2DJointSimulation::Box2DJointSimulation( const b2WorldId world )
        : mWorld{ world } {
        // At the origin, so a local anchor on it is the world point.
        const auto definition{ b2DefaultBodyDef() };
        mGround = b2CreateBody( mWorld, &definition );
    }

    auto Box2DJointSimulation::CreateJoint( const PhysicsJointDescription &description, eastl::string &error ) -> PhysicsJointID {
        MKT_BEGIN_PROFILER();
        error.clear();

        const auto a{ description.mActorA.IsValid() ? b2LoadBodyId( description.mActorA.mValue ) : b2_nullBodyId };
        const auto b{ description.mActorB.IsValid() ? b2LoadBodyId( description.mActorB.mValue ) : mGround };

        if ( !b2Body_IsValid( a ) || !b2Body_IsValid( b ) ) {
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

                const auto created{ Create( mWorld, a, b, *settings ) };

                if constexpr ( requires { Configure( created, *settings ); } ) {
                    Configure( created, *settings );
                }

                b2Joint_WakeBodies( created );
                joint = PhysicsJointID{ b2StoreJointId( created ) };
            }
            else {
                error = "Box2D has no joint of this kind.";
            }
        }, description.mSettings );

        return joint;
    }

    auto Box2DJointSimulation::UpdateJoint( const PhysicsJointID joint, const PhysicsJointSettings &settings ) -> bool {
        const auto id{ joint.IsValid() ? b2LoadJointId( joint.mValue ) : b2_nullJointId };

        if ( !b2Joint_IsValid( id ) ) {
            return false;
        }

        bool updated{};

        eastl::visit( [&]<typename T>( const T *source ) {
            if constexpr ( requires { Configure( id, *source ); } ) {
                if ( b2Joint_GetType( id ) == GetJointType<T>() && !FindSettingsError( *source ) ) {
                    Configure( id, *source );
                    b2Joint_WakeBodies( id );
                    updated = true;
                }
            }
        }, settings );

        return updated;
    }

    auto Box2DJointSimulation::ReadJoint( const PhysicsJointID joint, core::f32 &position ) const -> bool {
        const auto id{ joint.IsValid() ? b2LoadJointId( joint.mValue ) : b2_nullJointId };

        if ( !b2Joint_IsValid( id ) ) {
            return false;
        }

        switch ( b2Joint_GetType( id ) ) {
            case b2_distanceJoint:
                position = b2DistanceJoint_GetCurrentLength( id );
                return true;
            case b2_revoluteJoint:
                position = b2RevoluteJoint_GetCurrentAngle( id );
                return true;
            case b2_prismaticJoint:
                position = b2PrismaticJoint_GetCurrentTranslation( id );
                return true;
            default:
                return false;
        }
    }

    auto Box2DJointSimulation::ReadJointForce( const PhysicsJointID joint, core::f32 ) const -> core::f32 {
        const auto id{ joint.IsValid() ? b2LoadJointId( joint.mValue ) : b2_nullJointId };
        return b2Joint_IsValid( id ) ? b2Length( b2Joint_GetConstraintForce( id ) ) : 0.0f;
    }

    auto Box2DJointSimulation::DestroyJoint( const PhysicsJointID joint ) -> void {
        if ( joint.IsValid() ) {
            Destroy( b2LoadJointId( joint.mValue ) );
        }
    }

    // Each seam is a free hinge between the planks' facing ends, wherever the next plank lies.
    auto Box2DJointSimulation::CreateChain( eastl::span<const PhysicsChainLink> links, core::u64 ) -> PhysicsChainID {
        MKT_BEGIN_PROFILER();

        if ( links.size() < 2 ) {
            return {};
        }

        // The end of a plank toward another body, in the plank's frame.
        const auto getEndToward = []( const b2BodyId plank, const core::f32 halfLength, const b2BodyId other ) -> b2Vec2 {
            const auto side{ b2Body_GetLocalPoint( plank, b2Body_GetPosition( other ) ).x };
            return { side < 0.0f ? -halfLength : halfLength, 0.0f };
        };

        eastl::vector<b2JointId> joints{};
        joints.reserve( links.size() - 1 );

        for ( core::usize index{ 1 }; index < links.size(); ++index ) {
            const auto &previous{ links[index - 1] };
            const auto &next{ links[index] };

            if ( !previous.mActor.IsValid() || !next.mActor.IsValid() ) {
                continue;
            }

            const auto a{ b2LoadBodyId( previous.mActor.mValue ) };
            const auto b{ b2LoadBodyId( next.mActor.mValue ) };

            if ( !b2Body_IsValid( a ) || !b2Body_IsValid( b ) ) {
                continue;
            }

            auto definition{ b2DefaultRevoluteJointDef() };
            definition.base.bodyIdA = a;
            definition.base.bodyIdB = b;
            definition.base.localFrameA.p = getEndToward( a, previous.mHalfExtents.x, b );
            definition.base.localFrameB.p = getEndToward( b, next.mHalfExtents.x, a );
            definition.base.collideConnected = false;
            joints.push_back( b2CreateRevoluteJoint( mWorld, &definition ) );
        }

        const PhysicsChainID chain{ mNextChain++ };
        mChains.emplace( chain.mValue, eastl::move( joints ) );

        return chain;
    }

    auto Box2DJointSimulation::DestroyChain( const PhysicsChainID chain ) -> void {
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

#endif// MIKOTO_ENABLE_BOX2D
