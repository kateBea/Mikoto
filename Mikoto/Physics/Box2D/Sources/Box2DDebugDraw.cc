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

#include <Physics/Box2D/Box2DDebugDraw.hh>

#if defined( MIKOTO_ENABLE_BOX2D )

#include <EASTL/algorithm.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Core/Profiler.hh>

#include <Physics/Box2D/Box2DShape.hh>

namespace mikoto::physics {

    // The colours of Jolt's view: green while awake or static, red while asleep.
    static constexpr core::float4 kAwakeColor{ 0.56f, 0.93f, 0.56f, 1.0f };
    static constexpr core::float4 kAsleepColor{ 1.0f, 0.0f, 0.0f, 1.0f };

    static constexpr core::float4 kBoundsColor{ 0.8f, 0.8f, 0.8f, 1.0f };
    static constexpr core::float4 kXAxisColor{ 1.0f, 0.1f, 0.1f, 1.0f };
    static constexpr core::float4 kYAxisColor{ 0.1f, 1.0f, 0.1f, 1.0f };
    static constexpr core::float4 kMassColor{ 1.0f, 1.0f, 0.0f, 1.0f };
    static constexpr core::float4 kVelocityColor{ 0.2f, 0.6f, 1.0f, 1.0f };
    static constexpr core::float4 kJointColor{ 1.0f, 0.75f, 0.1f, 1.0f };
    static constexpr core::float4 kLimitColor{ 1.0f, 0.3f, 0.8f, 1.0f };
    static constexpr core::float4 kContactColor{ 1.0f, 0.45f, 0.1f, 1.0f };

    static constexpr core::i32 kCircleSegments{ 24 };

    // Sizes in metres.
    static constexpr core::f32 kAxisLength{ 0.5f };
    static constexpr core::f32 kMassMarkerSize{ 0.1f };
    static constexpr core::f32 kJointAxisLength{ 0.25f };
    static constexpr core::f32 kLimitRadius{ 0.5f };
    static constexpr core::f32 kLimitTickSize{ 0.15f };
    static constexpr core::f32 kContactMarkerSize{ 0.06f };
    static constexpr core::f32 kContactNormalLength{ 0.3f };

    /** Draws on one body's plane, z = depth. */
    struct Box2DPen {
        IPhysicsDebugRenderer &mRenderer;
        core::f64 mDepth{};

        auto Line( const b2Pos from, const b2Pos to, const core::float4 &color ) const -> void {
            mRenderer.DrawLine( { from.x, from.y, mDepth }, { to.x, to.y, mDepth }, color );
        }

        auto Ray( const b2Pos from, const b2Vec2 offset, const core::float4 &color ) const -> void {
            Line( from, b2OffsetPos( from, offset ), color );
        }

        auto Cross( const b2Pos center, const core::f32 size, const core::float4 &color ) const -> void {
            Line( b2OffsetPos( center, { -size, 0.0f } ), b2OffsetPos( center, { size, 0.0f } ), color );
            Line( b2OffsetPos( center, { 0.0f, -size } ), b2OffsetPos( center, { 0.0f, size } ), color );
        }

        /** An arc about center from one angle to another, counterclockwise, in radians. */
        auto Arc( const b2Pos center, const core::f32 radius, const core::f32 from, const core::f32 to, const core::float4 &color ) const -> void {
            const auto pointAt = [&]( const core::f32 angle ) {
                return b2OffsetPos( center, b2Vec2{ radius * glm::cos( angle ), radius * glm::sin( angle ) } );
            };

            const auto turn{ ( to - from ) / glm::two_pi<core::f32>() };
            const auto segments{ eastl::max( 1, static_cast<core::i32>( glm::ceil( turn * static_cast<core::f32>( kCircleSegments ) ) ) ) };
            auto previous{ pointAt( from ) };

            for ( core::i32 index{ 1 }; index <= segments; ++index ) {
                const auto next{ pointAt( glm::mix( from, to, static_cast<core::f32>( index ) / static_cast<core::f32>( segments ) ) ) };
                Line( previous, next, color );
                previous = next;
            }
        }
    };

    static auto DrawPrimitive( const Box2DPen &pen, const b2WorldTransform &transform, const Box2DPrimitive &primitive, const core::float4 &color ) -> void {
        switch ( primitive.mKind ) {
            case Box2DPrimitive::Kind::eCircle: {
                const auto center{ b2TransformWorldPoint( transform, primitive.mCircle.center ) };
                pen.Arc( center, primitive.mCircle.radius, 0.0f, glm::two_pi<core::f32>(), color );
                // A radius shows how the circle turns.
                pen.Ray( center, b2RotateVector( transform.q, { primitive.mCircle.radius, 0.0f } ), color );
                break;
            }
            case Box2DPrimitive::Kind::eCapsule: {
                const auto &capsule{ primitive.mCapsule };
                const auto a{ b2TransformWorldPoint( transform, capsule.center1 ) };
                const auto b{ b2TransformWorldPoint( transform, capsule.center2 ) };
                const auto axis{ b2Normalize( b2SubPos( b, a ) ) };
                const auto side{ b2MulSV( capsule.radius, b2LeftPerp( axis ) ) };
                const auto left{ glm::atan( side.y, side.x ) };

                pen.Line( b2OffsetPos( a, side ), b2OffsetPos( b, side ), color );
                pen.Line( b2OffsetPos( a, b2Neg( side ) ), b2OffsetPos( b, b2Neg( side ) ), color );
                pen.Arc( a, capsule.radius, left, left + glm::pi<core::f32>(), color );
                pen.Arc( b, capsule.radius, left - glm::pi<core::f32>(), left, color );
                break;
            }
            case Box2DPrimitive::Kind::ePolygon: {
                const auto &polygon{ primitive.mPolygon };

                for ( core::i32 index{}; index < polygon.count; ++index ) {
                    const auto &from{ polygon.vertices[index] };
                    const auto &to{ polygon.vertices[( index + 1 ) % polygon.count] };
                    pen.Line( b2TransformWorldPoint( transform, from ), b2TransformWorldPoint( transform, to ), color );
                }

                break;
            }
            case Box2DPrimitive::Kind::eSegment:
                pen.Line( b2TransformWorldPoint( transform, primitive.mSegment.point1 ), b2TransformWorldPoint( transform, primitive.mSegment.point2 ), color );
                break;
        }
    }

    static auto DrawFrame( const Box2DPen &pen, const b2WorldTransform &frame, const core::f32 length ) -> void {
        pen.Ray( frame.p, b2RotateVector( frame.q, { length, 0.0f } ), kXAxisColor );
        pen.Ray( frame.p, b2RotateVector( frame.q, { 0.0f, length } ), kYAxisColor );
    }

    static auto DrawLimits( const Box2DPen &pen, const b2JointId joint, const b2WorldTransform &a, const b2WorldTransform &b ) -> void {
        // A tick across the axis, at a distance along it from the first anchor.
        const auto drawTick = [&]( const b2Vec2 axis, const core::f32 distance ) {
            const auto side{ b2MulSV( kLimitTickSize, b2LeftPerp( axis ) ) };
            const auto center{ b2OffsetPos( a.p, b2MulSV( distance, axis ) ) };
            pen.Line( b2OffsetPos( center, side ), b2OffsetPos( center, b2Neg( side ) ), kLimitColor );
        };

        switch ( b2Joint_GetType( joint ) ) {
            case b2_revoluteJoint: {
                if ( !b2RevoluteJoint_IsLimitEnabled( joint ) ) {
                    break;
                }

                // The sector the second frame's X axis may point into.
                const auto zero{ b2Rot_GetAngle( a.q ) };
                const auto lower{ zero + b2RevoluteJoint_GetLowerLimit( joint ) };
                const auto upper{ zero + b2RevoluteJoint_GetUpperLimit( joint ) };
                pen.Arc( b.p, kLimitRadius, lower, upper, kLimitColor );
                pen.Ray( b.p, b2RotateVector( b2MakeRot( lower ), { kLimitRadius, 0.0f } ), kLimitColor );
                pen.Ray( b.p, b2RotateVector( b2MakeRot( upper ), { kLimitRadius, 0.0f } ), kLimitColor );
                break;
            }
            case b2_prismaticJoint: {
                const auto axis{ b2RotateVector( a.q, { 1.0f, 0.0f } ) };
                const auto lower{ b2PrismaticJoint_GetLowerLimit( joint ) };
                const auto upper{ b2PrismaticJoint_GetUpperLimit( joint ) };
                pen.Line( b2OffsetPos( a.p, b2MulSV( lower, axis ) ), b2OffsetPos( a.p, b2MulSV( upper, axis ) ), kLimitColor );
                drawTick( axis, lower );
                drawTick( axis, upper );
                break;
            }
            case b2_distanceJoint: {
                const auto axis{ b2Normalize( b2SubPos( b.p, a.p ) ) };
                drawTick( axis, b2DistanceJoint_GetLowerLimit( joint ) );
                // The rest length is the maximum, also where a spring lets it stretch further.
                drawTick( axis, b2DistanceJoint_GetRestLength( joint ) );
                break;
            }
            default:
                break;
        }
    }

    static auto DrawJoint( const Box2DPen &pen, const b2JointId joint, const PhysicsDebugDrawSettings &settings ) -> void {
        const auto bodyA{ b2Body_GetTransform( b2Joint_GetBodyA( joint ) ) };
        const auto bodyB{ b2Body_GetTransform( b2Joint_GetBodyB( joint ) ) };
        const auto a{ b2MulWorldTransforms( bodyA, b2Joint_GetLocalFrameA( joint ) ) };
        const auto b{ b2MulWorldTransforms( bodyB, b2Joint_GetLocalFrameB( joint ) ) };

        if ( settings.mConstraints ) {
            pen.Line( a.p, b.p, kJointColor );
            pen.Cross( a.p, kMassMarkerSize, kJointColor );
            pen.Cross( b.p, kMassMarkerSize, kJointColor );
        }

        if ( settings.mConstraintLimits ) {
            DrawLimits( pen, joint, a, b );
        }

        if ( settings.mConstraintFrames ) {
            DrawFrame( pen, a, kJointAxisLength );
            DrawFrame( pen, b, kJointAxisLength );
        }
    }

    // Both bodies of a pair list its joints and contacts: drawn from the first, or from either
    // when only the selected one is drawn.
    static auto IsDrawnFrom( const b2BodyId body, const b2BodyId first, const PhysicsDebugDrawSettings &settings ) -> bool {
        return settings.mSelectedOnly || B2_ID_EQUALS( body, first );
    }

    static auto DrawContacts( const Box2DPen &pen, const b2BodyId body, const PhysicsDebugDrawSettings &settings ) -> void {
        eastl::vector<b2ContactData> contacts( static_cast<core::usize>( b2Body_GetContactCapacity( body ) ) );
        const auto count{ b2Body_GetContactData( body, contacts.data(), static_cast<int>( contacts.size() ) ) };

        for ( int index{}; index < count; ++index ) {
            const auto &contact{ contacts[static_cast<core::usize>( index )] };
            const auto first{ b2Shape_GetBody( contact.shapeIdA ) };

            if ( !IsDrawnFrom( body, first, settings ) ) {
                continue;
            }

            const auto center{ b2Body_GetWorldCenter( first ) };

            for ( int point{}; point < contact.manifold.pointCount; ++point ) {
                const auto position{ b2OffsetPos( center, contact.manifold.points[point].anchorA ) };
                pen.Cross( position, kContactMarkerSize, kContactColor );
                pen.Ray( position, b2MulSV( kContactNormalLength, contact.manifold.normal ), kContactColor );
            }
        }
    }

    Box2DDebugDraw::Box2DDebugDraw( const Box2DPhysicsWorld &world )
        : mWorld{ world } {
    }

    auto Box2DDebugDraw::Draw( IPhysicsDebugRenderer &renderer, const PhysicsDebugDrawSettings &settings, const core::double3 & ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !settings.mEnabled ) {
            return;
        }

        const bool drawsJoints{ settings.mConstraints || settings.mConstraintLimits || settings.mConstraintFrames };
        eastl::vector<b2JointId> joints{};

        for ( const auto &[key, body]: mWorld.GetBodies() ) {
            if ( !b2Body_IsEnabled( body.mId ) || ( settings.mSelectedOnly && body.mUserData != settings.mSelectedEntity ) ) {
                continue;
            }

            const Box2DPen pen{ .mRenderer = renderer, .mDepth = body.mDepth };
            const auto transform{ b2Body_GetTransform( body.mId ) };
            const auto type{ b2Body_GetType( body.mId ) };

            if ( settings.mShapes && body.mShape ) {
                const auto &color{ type == b2_staticBody || b2Body_IsAwake( body.mId ) ? kAwakeColor : kAsleepColor };

                for ( const auto &primitive: static_cast<const Box2DShape &>( *body.mShape ).GetPrimitives() ) {
                    DrawPrimitive( pen, transform, primitive, color );
                }
            }

            if ( settings.mBoundingBoxes && !body.mShapes.empty() ) {
                const auto bounds{ b2Body_ComputeBounds( body.mId ) };
                const b2Pos lower{ b2ToPos( bounds.lowerBound ) };
                const b2Pos upper{ b2ToPos( bounds.upperBound ) };
                pen.Line( lower, { upper.x, lower.y }, kBoundsColor );
                pen.Line( { upper.x, lower.y }, upper, kBoundsColor );
                pen.Line( upper, { lower.x, upper.y }, kBoundsColor );
                pen.Line( { lower.x, upper.y }, lower, kBoundsColor );
            }

            if ( settings.mBodyAxes ) {
                DrawFrame( pen, transform, kAxisLength );
            }

            if ( type != b2_staticBody ) {
                const auto center{ b2Body_GetWorldCenter( body.mId ) };

                if ( settings.mCenterOfMass ) {
                    pen.Cross( center, kMassMarkerSize, kMassColor );
                }

                if ( settings.mVelocities ) {
                    // Where the body would be in a second.
                    pen.Ray( center, b2Body_GetLinearVelocity( body.mId ), kVelocityColor );
                }
            }

            if ( settings.mContactPoints ) {
                DrawContacts( pen, body.mId, settings );
            }

            if ( drawsJoints ) {
                joints.resize( static_cast<core::usize>( b2Body_GetJointCount( body.mId ) ) );
                ( void )b2Body_GetJoints( body.mId, joints.data(), static_cast<int>( joints.size() ) );

                for ( const auto joint: joints ) {
                    if ( IsDrawnFrom( body.mId, b2Joint_GetBodyA( joint ), settings ) ) {
                        DrawJoint( pen, joint, settings );
                    }
                }
            }
        }
    }

}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX2D
