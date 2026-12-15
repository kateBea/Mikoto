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


#include <Physics/Box2D/Box2DShape.hh>

#if defined( MIKOTO_ENABLE_BOX2D )

#include <box2d/math_functions.h>

#include <Core/Profiler.hh>

namespace mikoto::physics {

    // Box2D's smallest useful size: its linear slop, 0.5 cm ( B2_LINEAR_SLOP in core.h ).
    static constexpr core::f32 kMinimumSize{ 0.005f };

    // Box2D polygons have at most this many points ( B2_MAX_POLYGON_VERTICES ).
    static constexpr core::usize kMaximumPolygonPoints{ B2_MAX_POLYGON_VERTICES };

    static auto ToVec2( const core::float2 &value ) -> b2Vec2 {
        return b2Vec2{ value.x, value.y };
    }

    static auto TransformPrimitive( Box2DPrimitive primitive, const b2Transform &transform ) -> Box2DPrimitive {
        switch ( primitive.mKind ) {
            case Box2DPrimitive::Kind::eCircle:
                primitive.mCircle.center = b2TransformPoint( transform, primitive.mCircle.center );
                break;
            case Box2DPrimitive::Kind::eCapsule:
                primitive.mCapsule.center1 = b2TransformPoint( transform, primitive.mCapsule.center1 );
                primitive.mCapsule.center2 = b2TransformPoint( transform, primitive.mCapsule.center2 );
                break;
            case Box2DPrimitive::Kind::ePolygon:
                primitive.mPolygon = b2TransformPolygon( transform, &primitive.mPolygon );
                break;
            case Box2DPrimitive::Kind::eSegment:
                primitive.mSegment.point1 = b2TransformPoint( transform, primitive.mSegment.point1 );
                primitive.mSegment.point2 = b2TransformPoint( transform, primitive.mSegment.point2 );
                break;
        }

        return primitive;
    }

    static auto MakeBox( const core::float2 &halfExtents, const core::float2 &centre ) -> Box2DPrimitive {
        return { .mKind = Box2DPrimitive::Kind::ePolygon, .mPolygon = b2MakeOffsetBox( halfExtents.x, halfExtents.y, ToVec2( centre ), b2Rot_identity ) };
    }

    Box2DShape::Box2DShape( eastl::vector<Box2DPrimitive> primitives )
        : mPrimitives{ eastl::move( primitives ) } {
    }

    auto Box2DShape::MustBeStatic() const -> bool {
        for ( const auto &primitive: mPrimitives ) {
            if ( primitive.mKind != Box2DPrimitive::Kind::eSegment ) {
                return false;
            }
        }

        return true;
    }

    auto Box2DShape::GetPrimitives() const -> eastl::span<const Box2DPrimitive> {
        return { mPrimitives.data(), mPrimitives.size() };
    }

    auto Box2DShape::Cook( const ColliderShapeDescription &desc, eastl::string &error ) -> ShapeHandle {
        MKT_BEGIN_PROFILER();

        error.clear();
        const core::float2 scale{ desc.mScale };
        const core::float2 size{ glm::abs( scale ) };
        const core::float2 offset{ core::float2{ desc.mOffset } * scale };
        eastl::vector<Box2DPrimitive> primitives{};

        if ( glm::any( glm::lessThan( size, core::float2{ kMinimumSize } ) ) ) {
            error = "Collider scale must be nonzero in X and Y.";
            return {};
        }

        switch ( desc.mKind ) {
            case ColliderShapeKind::eBox: {
                const auto halfExtents{ core::float2{ desc.mDimensions } * size };

                if ( glm::any( glm::lessThan( halfExtents, core::float2{ kMinimumSize } ) ) ) {
                    error = "A box needs a positive size.";
                    return {};
                }

                primitives.push_back( MakeBox( halfExtents, offset ) );
                break;
            }

            case ColliderShapeKind::eSphere: {
                const auto radius{ desc.mDimensions.x * glm::max( size.x, size.y ) };

                if ( radius < kMinimumSize ) {
                    error = "A circle needs a positive radius.";
                    return {};
                }

                primitives.push_back( { .mKind = Box2DPrimitive::Kind::eCircle, .mCircle = { ToVec2( offset ), radius } } );
                break;
            }

            case ColliderShapeKind::eCapsule: {
                // A negative half height lies the capsule down ( CapsuleCollider2DComponent ).
                const bool upright{ desc.mDimensions.y >= 0.0f };
                const auto radius{ desc.mDimensions.x * ( upright ? size.x : size.y ) };
                const auto halfLength{ glm::abs( desc.mDimensions.y ) * ( upright ? size.y : size.x ) };

                if ( radius < kMinimumSize ) {
                    error = "A capsule needs a positive width.";
                    return {};
                }

                if ( halfLength < kMinimumSize ) {
                    primitives.push_back( { .mKind = Box2DPrimitive::Kind::eCircle, .mCircle = { ToVec2( offset ), radius } } );
                    break;
                }

                const core::float2 axis{ upright ? core::float2{ 0.0f, halfLength } : core::float2{ halfLength, 0.0f } };
                primitives.push_back( { .mKind = Box2DPrimitive::Kind::eCapsule, .mCapsule = { ToVec2( offset - axis ), ToVec2( offset + axis ), radius } } );
                break;
            }

            case ColliderShapeKind::eCylinder: {
                // Seen from the side, a cylinder is a box.
                primitives.push_back( MakeBox( core::float2{ desc.mDimensions.x, desc.mDimensions.y } * size, offset ) );
                break;
            }

            case ColliderShapeKind::ePolygon2D: {
                if ( desc.mPoints2D.size() < 3 || desc.mPoints2D.size() > kMaximumPolygonPoints ) {
                    error = "A polygon needs 3 to 8 points; split larger shapes into several colliders.";
                    return {};
                }

                eastl::vector<b2Vec2> points{};

                for ( const auto &point: desc.mPoints2D ) {
                    points.push_back( ToVec2( point * scale + offset ) );
                }

                const auto hull{ b2ComputeHull( points.data(), static_cast<int>( points.size() ) ) };

                if ( hull.count == 0 ) {
                    error = "The polygon's points have no area, or lie too close together.";
                    return {};
                }

                primitives.push_back( { .mKind = Box2DPrimitive::Kind::ePolygon, .mPolygon = b2MakePolygon( &hull, 0.0f ) } );
                break;
            }

            case ColliderShapeKind::eEdge2D: {
                const auto count{ desc.mPoints2D.size() };

                if ( count < 2 ) {
                    error = "An edge needs at least 2 points.";
                    return {};
                }

                const auto segments{ desc.mLoop && count > 2 ? count : count - 1 };

                for ( core::usize index{}; index < segments; ++index ) {
                    const auto from{ desc.mPoints2D[index] * scale + offset };
                    const auto to{ desc.mPoints2D[( index + 1 ) % count] * scale + offset };

                    if ( glm::distance( from, to ) >= kMinimumSize ) {
                        primitives.push_back( { .mKind = Box2DPrimitive::Kind::eSegment, .mSegment = { ToVec2( from ), ToVec2( to ) } } );
                    }
                }

                break;
            }

            case ColliderShapeKind::eRectangles2D: {
                for ( core::usize index{}; index + 1 < desc.mPoints2D.size(); index += 2 ) {
                    const auto lower{ desc.mPoints2D[index] * scale + offset };
                    const auto upper{ desc.mPoints2D[index + 1] * scale + offset };
                    primitives.push_back( MakeBox( glm::abs( upper - lower ) * 0.5f, ( lower + upper ) * 0.5f ) );
                }

                break;
            }

            case ColliderShapeKind::eCompound: {
                for ( const auto &part: desc.mParts ) {
                    if ( !part.mShape ) {
                        error = "Compound contains an invalid collider.";
                        return {};
                    }

                    // Every part was cooked by this backend ( one engine per world ).
                    const b2Transform transform{ ToVec2( core::float2{ part.mPosition } * scale + offset ), b2MakeRot( GetAngleAboutZ( part.mRotation ) ) };

                    for ( const auto &primitive: static_cast<const Box2DShape &>( *part.mShape ).GetPrimitives() ) {
                        primitives.push_back( TransformPrimitive( primitive, transform ) );
                    }
                }

                break;
            }

            default:
                error = "Box2D scenes use the 2D colliders ( box, circle, capsule, polygon, edge, tile map ).";
                return {};
        }

        // An empty tile map or edge still makes a valid body that touches nothing.
        return ShapeHandle{ new Box2DShape{ eastl::move( primitives ) } };
    }

}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX2D
