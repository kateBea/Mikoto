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

#include <Physics/Box3D/Box3DDebugDraw.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/algorithm.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Physics/Box3D/Box3DPhysicsWorld.hh>
#include <Physics/Box3D/Box3DUtility.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // The colours of Jolt's view.
    static constexpr float4 kAwakeColor{ 0.56f, 0.93f, 0.56f, 1.0f };
    static constexpr float4 kAsleepColor{ 1.0f, 0.0f, 0.0f, 1.0f };
    static constexpr float4 kBoundsColor{ 0.8f, 0.8f, 0.8f, 1.0f };
    static constexpr float4 kXAxisColor{ 1.0f, 0.1f, 0.1f, 1.0f };
    static constexpr float4 kYAxisColor{ 0.1f, 1.0f, 0.1f, 1.0f };
    static constexpr float4 kZAxisColor{ 0.2f, 0.4f, 1.0f, 1.0f };
    static constexpr float4 kMassColor{ 1.0f, 1.0f, 0.0f, 1.0f };
    static constexpr float4 kVelocityColor{ 0.2f, 0.6f, 1.0f, 1.0f };
    static constexpr float4 kJointColor{ 1.0f, 0.75f, 0.1f, 1.0f };
    static constexpr float4 kLimitColor{ 1.0f, 0.3f, 0.8f, 1.0f };
    static constexpr float4 kContactColor{ 1.0f, 0.45f, 0.1f, 1.0f };

    static constexpr i32 kCircleSegments{ 24 };
    static constexpr u32 kConeRays{ 8 };

    // Sizes in metres.
    static constexpr f32 kAxisLength{ 0.5f };
    static constexpr f32 kMassMarkerSize{ 0.1f };
    static constexpr f32 kJointAxisLength{ 0.25f };
    static constexpr f32 kLimitRadius{ 0.5f };
    static constexpr f32 kContactMarkerSize{ 0.06f };
    static constexpr f32 kContactNormalLength{ 0.3f };
    static constexpr f32 kPointScale{ 0.01f }; /**< Box3D gives the size of points in pixels */

    // How far from the camera the triangles of meshes and height fields are drawn, in metres.
    static constexpr f32 kMeshReach{ 30.0f };

    static auto ToColor( const b3HexColor color ) -> float4 {
        constexpr f32 kInverseByte{ 1.0f / 255.0f };
        return float4{ color >> 16 & 0xFF, color >> 8 & 0xFF, color & 0xFF, 255 } * kInverseByte;
    }

    static auto ToWorld( const PhysicsPose &pose, const float3 &point ) -> double3 {
        return pose.mPosition + double3{ pose.mRotation * point };
    }

    /** Two directions across @p axis. */
    static auto GetSides( const float3 &axis ) -> eastl::array<float3, 2> {
        const auto side{ glm::normalize( glm::cross( axis, glm::abs( axis.y ) < 0.9f ? float3{ 0.0f, 1.0f, 0.0f } : float3{ 1.0f, 0.0f, 0.0f } ) ) };
        return { side, glm::cross( axis, side ) };
    }

    // ---------------------------------------------------------------- Lines

    Box3DPen::Box3DPen( IPhysicsDebugRenderer &renderer, const double3 &camera )
        : mRenderer{ renderer },
          mCamera{ camera } {
    }

    auto Box3DPen::Line( const double3 &from, const double3 &to, const float4 &color ) const -> void {
        mRenderer.DrawLine( from, to, color );
    }

    auto Box3DPen::Cross( const double3 &center, const f32 size, const float4 &color ) const -> void {
        for ( glm::length_t axis{}; axis < 3; ++axis ) {
            double3 arm{};
            arm[axis] = size;
            Line( center - arm, center + arm, color );
        }
    }

    auto Box3DPen::Frame( const PhysicsPose &frame, const f32 length ) const -> void {
        Line( frame.mPosition, ToWorld( frame, { length, 0.0f, 0.0f } ), kXAxisColor );
        Line( frame.mPosition, ToWorld( frame, { 0.0f, length, 0.0f } ), kYAxisColor );
        Line( frame.mPosition, ToWorld( frame, { 0.0f, 0.0f, length } ), kZAxisColor );
    }

    auto Box3DPen::Box( const b3AABB &bounds, const float4 &color ) const -> void {
        const eastl::array corners{ ToFloat3( bounds.lowerBound ), ToFloat3( bounds.upperBound ) };

        const auto getCorner{ [&]( const u32 index ) {
            return double3{ corners[index & 1u].x, corners[index >> 1u & 1u].y, corners[index >> 2u & 1u].z };
        } };

        for ( u32 corner{}; corner < 8; ++corner ) {
            for ( const u32 axis: { 1u, 2u, 4u } ) {
                if ( ( corner & axis ) == 0 ) {
                    Line( getCorner( corner ), getCorner( corner | axis ), color );
                }
            }
        }
    }

    auto Box3DPen::Arc( const double3 &center, const float3 &x, const float3 &y, const f32 from, const f32 to, const float4 &color ) const -> void {
        const auto pointAt{ [&]( const f32 angle ) { return center + double3{ x * glm::cos( angle ) + y * glm::sin( angle ) }; } };
        const auto turn{ glm::abs( to - from ) / glm::two_pi<f32>() };
        const auto segments{ glm::max( 1, static_cast<i32>( glm::ceil( turn * static_cast<f32>( kCircleSegments ) ) ) ) };
        auto previous{ pointAt( from ) };

        for ( i32 index{ 1 }; index <= segments; ++index ) {
            const auto next{ pointAt( glm::mix( from, to, static_cast<f32>( index ) / static_cast<f32>( segments ) ) ) };
            Line( previous, next, color );
            previous = next;
        }
    }

    auto Box3DPen::Sphere( const double3 &center, const f32 radius, const float4 &color ) const -> void {
        const float3 x{ radius, 0.0f, 0.0f };
        const float3 y{ 0.0f, radius, 0.0f };
        const float3 z{ 0.0f, 0.0f, radius };
        Arc( center, x, y, 0.0f, glm::two_pi<f32>(), color );
        Arc( center, y, z, 0.0f, glm::two_pi<f32>(), color );
        Arc( center, z, x, 0.0f, glm::two_pi<f32>(), color );
    }

    auto Box3DPen::Capsule( const double3 &from, const double3 &to, const f32 radius, const float4 &color ) const -> void {
        const float3 along{ to - from };
        const auto length{ glm::length( along ) };

        if ( length <= 0.0f ) {
            Sphere( from, radius, color );
            return;
        }

        const auto axis{ along / length };
        const auto sides{ GetSides( axis ) };
        Arc( from, sides[0] * radius, sides[1] * radius, 0.0f, glm::two_pi<f32>(), color );
        Arc( to, sides[0] * radius, sides[1] * radius, 0.0f, glm::two_pi<f32>(), color );

        for ( const auto &side: sides ) {
            Line( from + double3{ side * radius }, to + double3{ side * radius }, color );
            Line( from - double3{ side * radius }, to - double3{ side * radius }, color );
            Arc( from, side * radius, -axis * radius, 0.0f, glm::pi<f32>(), color );
            Arc( to, side * radius, axis * radius, 0.0f, glm::pi<f32>(), color );
        }
    }

    // ---------------------------------------------------------------- Shapes

    auto Box3DPen::Mesh( const b3Mesh &mesh, const PhysicsPose &pose, const float4 &color ) const -> void {
        const auto *vertices{ b3GetMeshVertices( mesh.data ) };
        const auto *triangles{ b3GetMeshTriangles( mesh.data ) };
        const auto scale{ ToFloat3( mesh.scale ) };
        const auto camera{ glm::conjugate( pose.mRotation ) * float3{ mCamera - pose.mPosition } };

        for ( int index{}; index < mesh.data->triangleCount; ++index ) {
            const auto &triangle{ triangles[index] };
            const eastl::array corners{ scale * ToFloat3( vertices[triangle.index1] ), scale * ToFloat3( vertices[triangle.index2] ), scale * ToFloat3( vertices[triangle.index3] ) };
            const auto nearest{ glm::clamp( camera, glm::min( corners[0], glm::min( corners[1], corners[2] ) ), glm::max( corners[0], glm::max( corners[1], corners[2] ) ) ) };

            if ( glm::distance( camera, nearest ) > kMeshReach ) {
                continue;
            }

            for ( usize corner{}; corner < corners.size(); ++corner ) {
                Line( ToWorld( pose, corners[corner] ), ToWorld( pose, corners[( corner + 1 ) % corners.size()] ), color );
            }
        }
    }

    auto Box3DPen::HeightField( const b3HeightFieldData &field, const PhysicsPose &pose, const float4 &color ) const -> void {
        const auto *heights{ b3GetHeightFieldCompressedHeights( &field ) };
        const auto *materials{ b3GetHeightFieldMaterialIndices( &field ) };
        const auto scale{ ToFloat3( field.scale ) };
        const auto camera{ glm::conjugate( pose.mRotation ) * float3{ mCamera - pose.mPosition } };

        const auto getPoint{ [&]( const int x, const int z ) {
            const auto height{ field.minHeight + field.heightScale * static_cast<f32>( heights[z * field.columnCount + x] ) };
            return ToWorld( pose, scale * float3{ x, height, z } );
        } };
        const auto getFirst{ [&]( const f32 middle, const f32 spacing ) { return glm::max( static_cast<int>( ( middle - kMeshReach ) / spacing ), 0 ); } };
        const auto getEnd{ [&]( const f32 middle, const f32 spacing, const int count ) { return glm::clamp( static_cast<int>( ( middle + kMeshReach ) / spacing ) + 1, 0, count - 1 ); } };

        for ( int z{ getFirst( camera.z, scale.z ) }; z < getEnd( camera.z, scale.z, field.rowCount ); ++z ) {
            for ( int x{ getFirst( camera.x, scale.x ) }; x < getEnd( camera.x, scale.x, field.columnCount ); ++x ) {
                if ( materials[z * ( field.columnCount - 1 ) + x] == B3_HEIGHT_FIELD_HOLE ) {
                    continue;
                }

                Line( getPoint( x, z ), getPoint( x + 1, z ), color );
                Line( getPoint( x, z ), getPoint( x, z + 1 ), color );
                Line( getPoint( x + 1, z ), getPoint( x, z + 1 ), color );
            }
        }
    }

    auto Box3DPen::Shape( const b3ShapeId shape, const PhysicsPose &pose, const float4 &color ) const -> void {
        switch ( b3Shape_GetType( shape ) ) {
            case b3_sphereShape: {
                const auto sphere{ b3Shape_GetSphere( shape ) };
                const auto center{ ToWorld( pose, ToFloat3( sphere.center ) ) };
                Sphere( center, sphere.radius, color );
                // A radius shows how it turns.
                Line( center, center + double3{ pose.mRotation * float3{ sphere.radius, 0.0f, 0.0f } }, color );
                break;
            }
            case b3_capsuleShape: {
                const auto capsule{ b3Shape_GetCapsule( shape ) };
                Capsule( ToWorld( pose, ToFloat3( capsule.center1 ) ), ToWorld( pose, ToFloat3( capsule.center2 ) ), capsule.radius, color );
                break;
            }
            case b3_hullShape: {
                const auto *hull{ b3Shape_GetHull( shape ) };
                const auto *points{ b3GetHullPoints( hull ) };
                const auto *edges{ b3GetHullEdges( hull ) };

                for ( int index{}; index < hull->edgeCount; ++index ) {
                    // Each edge is there twice, once in each direction.
                    if ( index < edges[index].twin ) {
                        Line( ToWorld( pose, ToFloat3( points[edges[index].origin] ) ), ToWorld( pose, ToFloat3( points[edges[edges[index].twin].origin] ) ), color );
                    }
                }

                break;
            }
            case b3_meshShape:
                Mesh( b3Shape_GetMesh( shape ), pose, color );
                break;
            case b3_heightShape:
                HeightField( *b3Shape_GetHeightField( shape ), pose, color );
                break;
            default:
                break;
        }
    }

    auto Box3DPen::Shapes( const b3BodyId body ) const -> void {
        eastl::vector<b3ShapeId> shapes( static_cast<usize>( b3Body_GetShapeCount( body ) ) );
        static_cast<void>( b3Body_GetShapes( body, shapes.data(), static_cast<int>( shapes.size() ) ) );

        const auto pose{ ToPose( b3Body_GetTransform( body ) ) };
        const auto &color{ b3Body_GetType( body ) == b3_staticBody || b3Body_IsAwake( body ) ? kAwakeColor : kAsleepColor };

        for ( const auto shape: shapes ) {
            Shape( shape, pose, color );
        }
    }

    // ---------------------------------------------------------------- Contacts and joints

    auto Box3DPen::Contacts( const b3BodyId body, const bool isAlone ) const -> void {
        eastl::vector<b3ContactData> contacts( static_cast<usize>( b3Body_GetContactCapacity( body ) ) );
        contacts.resize( static_cast<usize>( b3Body_GetContactData( body, contacts.data(), static_cast<int>( contacts.size() ) ) ) );

        for ( const auto &contact: contacts ) {
            const auto first{ b3Shape_GetBody( contact.shapeIdA ) };

            // Both bodies of a pair list it.
            if ( !isAlone && !B3_ID_EQUALS( body, first ) ) {
                continue;
            }

            const auto center{ b3Body_GetWorldCenterOfMass( first ) };

            for ( int index{}; index < contact.manifoldCount; ++index ) {
                const auto &manifold{ contact.manifolds[index] };

                for ( int point{}; point < manifold.pointCount; ++point ) {
                    const auto position{ ToDouble3( center + manifold.points[point].anchorA ) };
                    Cross( position, kContactMarkerSize, kContactColor );
                    Line( position, position + double3{ ToFloat3( manifold.normal ) * kContactNormalLength }, kContactColor );
                }
            }
        }
    }

    auto Box3DPen::Joint( const b3JointId joint, const PhysicsDebugDrawSettings &settings ) const -> void {
        const auto a{ ToPose( b3MulWorldTransforms( b3Body_GetTransform( b3Joint_GetBodyA( joint ) ), b3Joint_GetLocalFrameA( joint ) ) ) };
        const auto b{ ToPose( b3MulWorldTransforms( b3Body_GetTransform( b3Joint_GetBodyB( joint ) ), b3Joint_GetLocalFrameB( joint ) ) ) };

        if ( settings.mConstraints ) {
            Line( a.mPosition, b.mPosition, kJointColor );
            Cross( a.mPosition, kMassMarkerSize, kJointColor );
            Cross( b.mPosition, kMassMarkerSize, kJointColor );
        }

        if ( settings.mConstraintFrames ) {
            Frame( a, kJointAxisLength );
            Frame( b, kJointAxisLength );
        }

        if ( !settings.mConstraintLimits ) {
            return;
        }

        const auto x{ a.mRotation * float3{ kLimitRadius, 0.0f, 0.0f } };
        const auto y{ a.mRotation * float3{ 0.0f, kLimitRadius, 0.0f } };
        const auto z{ a.mRotation * float3{ 0.0f, 0.0f, kLimitRadius } };

        switch ( b3Joint_GetType( joint ) ) {
            case b3_revoluteJoint: {
                if ( !b3RevoluteJoint_IsLimitEnabled( joint ) ) {
                    break;
                }

                // The sector the second frame's X axis may point into.
                const auto lower{ b3RevoluteJoint_GetLowerLimit( joint ) };
                const auto upper{ b3RevoluteJoint_GetUpperLimit( joint ) };
                Arc( a.mPosition, x, y, lower, upper, kLimitColor );

                for ( const auto angle: { lower, upper } ) {
                    Line( a.mPosition, a.mPosition + double3{ x * glm::cos( angle ) + y * glm::sin( angle ) }, kLimitColor );
                }

                break;
            }
            case b3_prismaticJoint: {
                const auto axis{ x / kLimitRadius };
                const auto lower{ a.mPosition + double3{ axis * b3PrismaticJoint_GetLowerLimit( joint ) } };
                const auto upper{ a.mPosition + double3{ axis * b3PrismaticJoint_GetUpperLimit( joint ) } };
                Line( lower, upper, kLimitColor );
                Cross( lower, kMassMarkerSize, kLimitColor );
                Cross( upper, kMassMarkerSize, kLimitColor );
                break;
            }
            case b3_sphericalJoint: {
                if ( !b3SphericalJoint_IsConeLimitEnabled( joint ) ) {
                    break;
                }

                // The cone the second frame's Z axis stays in.
                const auto angle{ b3SphericalJoint_GetConeLimit( joint ) };
                const auto rim{ a.mPosition + double3{ z * glm::cos( angle ) } };
                const auto width{ glm::sin( angle ) };
                Arc( rim, x * width, y * width, 0.0f, glm::two_pi<f32>(), kLimitColor );

                for ( u32 ray{}; ray < kConeRays; ++ray ) {
                    const auto around{ glm::two_pi<f32>() * static_cast<f32>( ray ) / static_cast<f32>( kConeRays ) };
                    Line( a.mPosition, rim + double3{ ( x * glm::cos( around ) + y * glm::sin( around ) ) * width }, kLimitColor );
                }

                break;
            }
            default:
                break;
        }
    }

    auto Box3DPen::MakeCallbacks() const -> b3DebugDraw {
        auto draw{ b3DefaultDebugDraw() };
        draw.context = const_cast<Box3DPen *>( this );
        draw.DrawSegmentFcn = []( const b3Pos from, const b3Pos to, const b3HexColor color, void *context ) {
            static_cast<const Box3DPen *>( context )->Line( ToDouble3( from ), ToDouble3( to ), ToColor( color ) );
        };
        draw.DrawPointFcn = []( const b3Pos point, const float size, const b3HexColor color, void *context ) {
            static_cast<const Box3DPen *>( context )->Cross( ToDouble3( point ), size * kPointScale, ToColor( color ) );
        };
        draw.DrawSphereFcn = []( const b3Pos center, const float radius, const b3HexColor color, float, void *context ) {
            static_cast<const Box3DPen *>( context )->Sphere( ToDouble3( center ), radius, ToColor( color ) );
        };
        draw.DrawCapsuleFcn = []( const b3Pos from, const b3Pos to, const float radius, const b3HexColor color, float, void *context ) {
            static_cast<const Box3DPen *>( context )->Capsule( ToDouble3( from ), ToDouble3( to ), radius, ToColor( color ) );
        };
        draw.DrawBoundsFcn = []( const b3AABB bounds, const b3HexColor color, void *context ) {
            static_cast<const Box3DPen *>( context )->Box( bounds, ToColor( color ) );
        };
        return draw;
    }

    // ---------------------------------------------------------------- The world's view

    Box3DDebugDraw::Box3DDebugDraw( const Box3DPhysicsWorld &world )
        : mWorld{ world } {
    }

    auto Box3DDebugDraw::Draw( IPhysicsDebugRenderer &renderer, const PhysicsDebugDrawSettings &settings, const double3 &camera ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !settings.mEnabled ) {
            return;
        }

        const Box3DPen pen{ renderer, camera };
        const bool drawsJoints{ settings.mConstraints || settings.mConstraintLimits || settings.mConstraintFrames };
        eastl::vector<b3JointId> joints{};

        for ( const auto &[key, body]: mWorld.GetBodies() ) {
            const auto id{ body.mId };

            if ( !b3Body_IsEnabled( id ) || ( settings.mSelectedOnly && body.mUserData != settings.mSelectedEntity ) ) {
                continue;
            }

            const auto pose{ ToPose( b3Body_GetTransform( id ) ) };

            if ( settings.mShapes ) {
                pen.Shapes( id );

                for ( const auto field: body.mFields ) {
                    pen.Shapes( field );
                }
            }

            for ( const auto shape: body.mShapes ) {
                if ( settings.mBoundingBoxes ) {
                    pen.Box( b3Shape_GetAABB( shape ), kBoundsColor );
                }
            }

            if ( settings.mBodyAxes ) {
                pen.Frame( pose, kAxisLength );
            }

            if ( b3Body_GetType( id ) != b3_staticBody ) {
                const auto center{ ToDouble3( b3Body_GetWorldCenterOfMass( id ) ) };

                if ( settings.mCenterOfMass ) {
                    pen.Cross( center, kMassMarkerSize, kMassColor );
                }

                if ( settings.mVelocities ) {
                    // Where the body would be in a second.
                    pen.Line( center, center + double3{ ToFloat3( b3Body_GetLinearVelocity( id ) ) }, kVelocityColor );
                }
            }

            if ( settings.mContactPoints ) {
                pen.Contacts( id, settings.mSelectedOnly );
            }

            if ( !drawsJoints ) {
                continue;
            }

            joints.resize( static_cast<usize>( b3Body_GetJointCount( id ) ) );
            static_cast<void>( b3Body_GetJoints( id, joints.data(), static_cast<int>( joints.size() ) ) );

            for ( const auto joint: joints ) {
                if ( settings.mSelectedOnly || B3_ID_EQUALS( id, b3Joint_GetBodyA( joint ) ) ) {
                    pen.Joint( joint, settings );
                }
            }
        }
    }
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D
