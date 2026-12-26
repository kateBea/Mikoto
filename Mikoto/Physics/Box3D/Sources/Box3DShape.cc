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

#include <Physics/Box3D/Box3DShape.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Physics/Box3D/Box3DUtility.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    static constexpr f32 kSmallestScale{ 1.0e-5f };
    static constexpr f32 kSmallestNormal2{ 1.0e-4f };

    // A hull counts its half edges in a byte; this many corners always fit, whatever they span.
    static constexpr int kMostHullCorners{ 44 };

    // Sides of what is round around one axis.
    static constexpr u32 kCylinderSides{ 24 };

    // Vertices of a mesh this close, in metres, are one, so its triangles know their neighbours.
    static constexpr f32 kWeldDistance{ 1.0e-3f };

    // Box3D has no endless plane: a slab this far to each side, in metres.
    static constexpr f32 kPlaneExtent{ 1000.0f };
    static constexpr f32 kPlaneThickness{ 10.0f };

    /** Where a primitive goes: turned, moved, then scaled. */
    struct Placement {
        float3 mPosition{};
        quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        float3 mScale{ 1.0f };

        MKT_NODISCARD auto operator==( const Placement & ) const -> bool = default;

        MKT_NODISCARD auto Apply( const float3 &point ) const -> float3 {
            return mScale * ( mRotation * point + mPosition );
        }

        MKT_NODISCARD auto GetLargestScale() const -> f32 {
            const auto scale{ glm::abs( mScale ) };
            return glm::max( scale.x, glm::max( scale.y, scale.z ) );
        }

        MKT_NODISCARD auto IsMirrored() const -> bool {
            return mScale.x * mScale.y * mScale.z < 0.0f;
        }
    };

    static auto MakeSphere( const float3 &center, const f32 radius ) -> Box3DPrimitive {
        return {
            .mKind = Box3DPrimitive::Kind::eSphere,
            .mSphere = {
                .center = ToBox3D( center ),
                .radius = radius,
            },
        };
    }

    static auto MakeHull( const eastl::span<const b3Vec3> points ) -> Box3DPrimitive {
        auto *hull{ b3CreateHull( points.data(), static_cast<int>( points.size() ), kMostHullCorners ) };

        if ( !hull ) {
            MKT_THROW_RUNTIME_ERROR( "Collider needs nonzero volume. For flat geometry, use a static triangle mesh collider." );
        }

        return {
            .mKind = Box3DPrimitive::Kind::eHull,
            .mHull = { hull, []( const b3HullData *data ) { b3DestroyHull( const_cast<b3HullData *>( data ) ); } },
        };
    }

    static auto MakeMesh( eastl::vector<b3Vec3> vertices, eastl::vector<i32> indices ) -> Box3DPrimitive {
        b3MeshDef definition{};
        definition.vertices = vertices.data();
        definition.indices = indices.data();
        definition.weldTolerance = kWeldDistance;
        definition.vertexCount = static_cast<int>( vertices.size() );
        definition.triangleCount = static_cast<int>( indices.size() / 3 );
        definition.weldVertices = true;
        definition.identifyEdges = true;
        auto *mesh{ b3CreateMesh( &definition, nullptr, 0 ) };

        if ( !mesh ) {
            MKT_THROW_RUNTIME_ERROR( "Mesh collider has no usable triangle." );
        }

        return {
            .mKind = Box3DPrimitive::Kind::eMesh,
            .mMesh = { mesh, []( const b3MeshData *data ) { b3DestroyMesh( const_cast<b3MeshData *>( data ) ); } },
        };
    }

    static auto MakeBox( const float3 &center, const float3 &extents ) -> Box3DPrimitive {
        eastl::array<b3Vec3, 8> corners{};

        for ( u32 index{}; index < corners.size(); ++index ) {
            const float3 side{ ( index & 1u ) != 0 ? 1.0f : -1.0f, ( index & 2u ) != 0 ? 1.0f : -1.0f, ( index & 4u ) != 0 ? 1.0f : -1.0f };
            corners[index] = ToBox3D( center + side * extents );
        }

        return MakeHull( corners );
    }

    /** What a circle at one height and one at another span. */
    static auto MakeFrustum( const f32 topHeight, const f32 topRadius, const f32 bottomHeight, const f32 bottomRadius ) -> Box3DPrimitive {
        eastl::array<b3Vec3, 2 * kCylinderSides> points{};

        for ( u32 side{}; side < kCylinderSides; ++side ) {
            const auto angle{ glm::two_pi<f32>() * static_cast<f32>( side ) / static_cast<f32>( kCylinderSides ) };
            const auto x{ glm::cos( angle ) };
            const auto z{ glm::sin( angle ) };
            points[2 * side] = { topRadius * x, topHeight, topRadius * z };
            points[2 * side + 1] = { bottomRadius * x, bottomHeight, bottomRadius * z };
        }

        return MakeHull( points );
    }

    static auto CookRound( const ColliderShapeDescription &description, eastl::vector<Box3DPrimitive> &primitives ) -> void {
        const auto scale{ glm::abs( description.mScale ) };
        const auto radial{ glm::max( scale.x, scale.z ) };
        const auto top{ description.mDimensions.x * radial };
        const auto bottom{ description.mDimensions.z * radial };
        const auto height{ description.mDimensions.y * scale.y };

        if ( top <= 0.0f || height <= 0.0f || ( description.mKind != ColliderShapeKind::eCylinder && bottom <= 0.0f ) ) {
            MKT_THROW_RUNTIME_ERROR( "Collider radii and half height must be positive." );
        }

        if ( description.mKind == ColliderShapeKind::eCylinder ) {
            primitives.push_back( MakeFrustum( height, top, -height, top ) );
            return;
        }

        if ( description.mKind == ColliderShapeKind::eTaperedCylinder ) {
            primitives.push_back( MakeFrustum( height, top, -height, bottom ) );
            return;
        }

        // Two balls and the cone that touches both; a ball inside the other one adds nothing.
        const auto slope{ ( bottom - top ) / ( 2.0f * height ) };

        if ( slope > -1.0f ) {
            primitives.push_back( MakeSphere( { 0.0f, -height, 0.0f }, bottom ) );
        }

        if ( slope < 1.0f ) {
            primitives.push_back( MakeSphere( { 0.0f, height, 0.0f }, top ) );
        }

        if ( glm::abs( slope ) < 1.0f ) {
            const auto across{ glm::sqrt( 1.0f - slope * slope ) };
            primitives.push_back( MakeFrustum( height + top * slope, top * across, -height + bottom * slope, bottom * across ) );
        }
    }

    static auto CookPlane( const ColliderShapeDescription &description ) -> Box3DPrimitive {
        if ( glm::dot( description.mDimensions, description.mDimensions ) < kSmallestNormal2 ) {
            MKT_THROW_RUNTIME_ERROR( "Plane normal must be nonzero." );
        }

        const auto stretched{ description.mDimensions / description.mScale };
        const auto normal{ glm::normalize( stretched ) };
        const auto distance{ description.mPlaneDistance / glm::length( stretched ) };
        const auto side{ glm::normalize( glm::cross( normal, glm::abs( normal.y ) < 0.9f ? float3{ 0.0f, 1.0f, 0.0f } : float3{ 1.0f, 0.0f, 0.0f } ) ) };
        const auto other{ glm::cross( normal, side ) };
        eastl::array<b3Vec3, 8> corners{};

        for ( u32 index{}; index < corners.size(); ++index ) {
            const auto along{ ( index & 1u ) != 0 ? kPlaneExtent : -kPlaneExtent };
            const auto across{ ( index & 2u ) != 0 ? kPlaneExtent : -kPlaneExtent };
            const auto depth{ ( index & 4u ) != 0 ? kPlaneThickness : 0.0f };
            corners[index] = ToBox3D( normal * ( distance - depth ) + side * along + other * across );
        }

        return MakeHull( corners );
    }

    static auto CookHeightField( const ColliderShapeDescription &description ) -> Box3DPrimitive {
        const auto count{ description.mSampleCount };

        if ( !description.mHeights || count < 2 || description.mHeights->size() != usize{ count } * count || glm::any( glm::lessThanEqual( description.mDimensions, float3{} ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "Heightfield needs a square grid of samples and positive spacing." );
        }

        auto heights{ *description.mHeights };
        auto lowest{ eastl::numeric_limits<f32>::max() };
        auto highest{ eastl::numeric_limits<f32>::lowest() };

        for ( const auto height: heights ) {
            if ( height != kHeightFieldNoCollision ) {
                lowest = glm::min( lowest, height );
                highest = glm::max( highest, height );
            }
        }

        if ( lowest > highest ) {
            MKT_THROW_RUNTIME_ERROR( "Heightfield has no sample with collision." );
        }

        // Samples can't be missing in Box3D, squares between them can.
        const auto squares{ count - 1 };
        eastl::vector<u8> materials( usize{ squares } * squares, 0 );

        for ( u32 z{}; z < squares; ++z ) {
            for ( u32 x{}; x < squares; ++x ) {
                const auto first{ usize{ z } * count + x };
                const bool isOpen{ heights[first] == kHeightFieldNoCollision || heights[first + 1] == kHeightFieldNoCollision ||
                                   heights[first + count] == kHeightFieldNoCollision || heights[first + count + 1] == kHeightFieldNoCollision };

                if ( isOpen ) {
                    materials[usize{ z } * squares + x] = B3_HEIGHT_FIELD_HOLE;
                }
            }
        }

        eastl::replace( heights.begin(), heights.end(), kHeightFieldNoCollision, lowest );

        b3HeightFieldDef definition{};
        definition.heights = heights.data();
        definition.materialIndices = materials.data();
        definition.scale = ToBox3D( description.mDimensions * glm::abs( description.mScale ) );
        definition.countX = static_cast<int>( count );
        definition.countZ = static_cast<int>( count );
        definition.globalMinimumHeight = lowest;
        definition.globalMaximumHeight = highest;

        return {
            .mKind = Box3DPrimitive::Kind::eHeightField,
            .mHeightField = { b3CreateHeightField( &definition ), []( const b3HeightFieldData *data ) { b3DestroyHeightField( const_cast<b3HeightFieldData *>( data ) ); } },
        };
    }

    static auto CookMesh( const ColliderShapeDescription &description ) -> Box3DPrimitive {
        if ( description.mVertices.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "Mesh collider needs a mesh with retained CPU geometry." );
        }

        eastl::vector<b3Vec3> points{};
        points.reserve( description.mVertices.size() );

        for ( const auto &vertex: description.mVertices ) {
            points.push_back( ToBox3D( vertex * description.mScale ) );
        }

        if ( description.mIsConvex ) {
            return MakeHull( points );
        }

        if ( description.mIndices.empty() || description.mIndices.size() % 3 != 0 ) {
            MKT_THROW_RUNTIME_ERROR( "Mesh collider needs triangle indices." );
        }

        const Placement placement{ .mScale = description.mScale };
        eastl::vector<i32> indices( description.mIndices.begin(), description.mIndices.end() );

        for ( const auto index: description.mIndices ) {
            if ( index >= points.size() ) {
                MKT_THROW_RUNTIME_ERROR( "Mesh collider index is out of range." );
            }
        }

        // A mirrored triangle faces the other way.
        for ( usize first{}; placement.IsMirrored() && first < indices.size(); first += 3 ) {
            eastl::swap( indices[first + 1], indices[first + 2] );
        }

        return MakeMesh( eastl::move( points ), eastl::move( indices ) );
    }

    /** A cooked primitive somewhere else, for compounds and offsets. */
    static auto Place( const Box3DPrimitive &source, const Placement &placement ) -> Box3DPrimitive {
        // Pieces of broken things are cooked where they are; they stay shared.
        if ( placement == Placement{} ) {
            return source;
        }

        auto primitive{ source };

        switch ( source.mKind ) {
            case Box3DPrimitive::Kind::eSphere:
                primitive.mSphere.center = ToBox3D( placement.Apply( ToFloat3( source.mSphere.center ) ) );
                primitive.mSphere.radius *= placement.GetLargestScale();
                break;
            case Box3DPrimitive::Kind::eCapsule:
                primitive.mCapsule.center1 = ToBox3D( placement.Apply( ToFloat3( source.mCapsule.center1 ) ) );
                primitive.mCapsule.center2 = ToBox3D( placement.Apply( ToFloat3( source.mCapsule.center2 ) ) );
                primitive.mCapsule.radius *= placement.GetLargestScale();
                break;
            case Box3DPrimitive::Kind::eHull: {
                const auto *corners{ b3GetHullPoints( source.mHull.get() ) };
                eastl::vector<b3Vec3> points( corners, corners + source.mHull->vertexCount );

                for ( auto &point: points ) {
                    point = ToBox3D( placement.Apply( ToFloat3( point ) ) );
                }

                return MakeHull( points );
            }
            case Box3DPrimitive::Kind::eMesh: {
                const auto *vertices{ b3GetMeshVertices( source.mMesh.get() ) };
                const auto *triangles{ b3GetMeshTriangles( source.mMesh.get() ) };
                eastl::vector<b3Vec3> points( vertices, vertices + source.mMesh->vertexCount );
                eastl::vector<i32> indices{};
                indices.reserve( usize{ 3 } * static_cast<usize>( source.mMesh->triangleCount ) );

                for ( auto &point: points ) {
                    point = ToBox3D( placement.Apply( ToFloat3( point ) ) );
                }

                for ( int triangle{}; triangle < source.mMesh->triangleCount; ++triangle ) {
                    const auto &corners{ triangles[triangle] };
                    indices.push_back( corners.index1 );
                    indices.push_back( placement.IsMirrored() ? corners.index3 : corners.index2 );
                    indices.push_back( placement.IsMirrored() ? corners.index2 : corners.index3 );
                }

                return MakeMesh( eastl::move( points ), eastl::move( indices ) );
            }
            case Box3DPrimitive::Kind::eHeightField:
                if ( placement.mRotation != quat{ 1.0f, 0.0f, 0.0f, 0.0f } || placement.mScale != float3{ 1.0f } ) {
                    MKT_THROW_RUNTIME_ERROR( "Box3D can't turn or scale a heightfield inside a compound." );
                }

                primitive.mOffset = placement.Apply( source.mOffset );
                break;
        }

        return primitive;
    }

    static auto CookPrimitives( const ColliderShapeDescription &description ) -> eastl::vector<Box3DPrimitive> {
        const auto scale{ glm::abs( description.mScale ) };

        if ( glm::any( glm::lessThan( scale, float3{ kSmallestScale } ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "Collider scale must be nonzero on every axis." );
        }

        eastl::vector<Box3DPrimitive> primitives{};

        switch ( description.mKind ) {
            // Box2D's alone.
            case ColliderShapeKind::ePolygon2D:
            case ColliderShapeKind::eEdge2D:
            case ColliderShapeKind::eRectangles2D:
                MKT_THROW_RUNTIME_ERROR( "2D colliders need a 2D scene ( Box2D )." );
            case ColliderShapeKind::eBox: {
                const auto extents{ description.mDimensions * scale };

                if ( glm::any( glm::lessThanEqual( extents, float3{} ) ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Box half extents must be positive." );
                }

                primitives.push_back( MakeBox( {}, extents ) );
                break;
            }
            case ColliderShapeKind::eSphere: {
                const auto radius{ description.mDimensions.x * glm::max( scale.x, glm::max( scale.y, scale.z ) ) };

                if ( radius <= 0.0f ) {
                    MKT_THROW_RUNTIME_ERROR( "Sphere radius must be positive." );
                }

                primitives.push_back( MakeSphere( {}, radius ) );
                break;
            }
            case ColliderShapeKind::eCapsule: {
                const auto radius{ description.mDimensions.x * glm::max( scale.x, scale.z ) };
                const auto height{ description.mDimensions.y * scale.y };

                if ( radius <= 0.0f || height < 0.0f ) {
                    MKT_THROW_RUNTIME_ERROR( "Capsule radius must be positive and half height nonnegative." );
                }

                if ( 2.0f * height <= B3_MIN_CAPSULE_LENGTH ) {
                    primitives.push_back( MakeSphere( {}, radius ) );
                    break;
                }

                primitives.push_back( {
                    .mKind = Box3DPrimitive::Kind::eCapsule,
                    .mCapsule = {
                        .center1 = { 0.0f, -height, 0.0f },
                        .center2 = { 0.0f, height, 0.0f },
                        .radius = radius,
                    },
                } );
                break;
            }
            case ColliderShapeKind::eCylinder:
            case ColliderShapeKind::eTaperedCapsule:
            case ColliderShapeKind::eTaperedCylinder:
                CookRound( description, primitives );
                break;
            case ColliderShapeKind::eMesh:
                primitives.push_back( CookMesh( description ) );
                break;
            case ColliderShapeKind::ePlane:
                primitives.push_back( CookPlane( description ) );
                break;
            case ColliderShapeKind::eHeightField:
                primitives.push_back( CookHeightField( description ) );
                break;
            case ColliderShapeKind::eCompound:
                for ( const auto &part: description.mParts ) {
                    if ( !part.mShape ) {
                        MKT_THROW_RUNTIME_ERROR( "Compound contains an invalid collider." );
                    }

                    const Placement placement{
                        .mPosition = part.mPosition,
                        .mRotation = part.mRotation,
                        .mScale = description.mScale,
                    };

                    // Every part was cooked by this backend ( one engine per world ).
                    for ( const auto &primitive: static_cast<const Box3DShape &>( *part.mShape ).GetPrimitives() ) {
                        primitives.push_back( Place( primitive, placement ) );
                    }
                }

                if ( primitives.empty() ) {
                    MKT_THROW_RUNTIME_ERROR( "Compound collider needs at least one valid child shape." );
                }

                break;
        }

        const auto offset{ description.mOffset * description.mScale };

        if ( offset != float3{} ) {
            for ( auto &primitive: primitives ) {
                primitive = Place( primitive, Placement{ .mPosition = offset } );
            }
        }

        return primitives;
    }

    Box3DShape::Box3DShape( eastl::vector<Box3DPrimitive> primitives, const float3 &centerOfMassOffset )
        : mPrimitives{ eastl::move( primitives ) },
          mCenterOfMassOffset{ centerOfMassOffset } {
    }

    auto Box3DShape::MustBeStatic() const -> bool {
        return eastl::any_of( mPrimitives.begin(), mPrimitives.end(), []( const Box3DPrimitive &primitive ) {
            return primitive.mKind == Box3DPrimitive::Kind::eMesh || primitive.mKind == Box3DPrimitive::Kind::eHeightField;
        } );
    }

    auto Box3DShape::GetPrimitives() const -> eastl::span<const Box3DPrimitive> {
        return mPrimitives;
    }

    auto Box3DShape::GetCenterOfMassOffset() const -> const float3 & {
        return mCenterOfMassOffset;
    }

    auto Box3DShape::Cook( const ColliderShapeDescription &description, eastl::string &error ) -> ShapeHandle {
        MKT_BEGIN_PROFILER();
        error.clear();

        try {
            return ShapeHandle{ new Box3DShape{ CookPrimitives( description ), description.mCenterOfMassOffset } };
        } catch ( const std::exception &exception ) {
            error = exception.what();
            return {};
        }
    }
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D
