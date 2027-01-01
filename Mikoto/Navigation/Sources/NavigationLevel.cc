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

#include <cmath>
#include <numbers>
#include <string_view>

#include <ankerl/unordered_dense.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/numeric_limits.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Math/ConvexHull.hh>

#include <Navigation/NavigationLevel.hh>

namespace mikoto::navigation {

    using physics::ColliderShapeKind;

    static constexpr core::f32 kInfinity{ eastl::numeric_limits<core::f32>::infinity() };

    // A fourth of the radius keeps a doorway about as wide as it is, and a fourth of a step tells it from a wall.
    static constexpr core::f32 kCellsPerRadius{ 4.0f };
    static constexpr core::f32 kLevelsPerStep{ 4.0f };
    static constexpr core::f32 kLeastCellSize{ 0.02f };

    // Round bodies are looked at as if they had this many sides.
    static constexpr core::u32 kRoundSides{ 12 };
    static constexpr core::u32 kBallRings{ 4 };

    // A convex mesh is simplified until this is left of it.
    static constexpr core::u32 kMostHullPoints{ 48 };
    static constexpr core::f32 kHullTolerance{ 0.01f };

    // How far what stands on the ground of a 2D world reaches up, and how deep everything goes.
    static constexpr core::f32 kFlatHeight{ 100.0f };
    static constexpr core::f32 kFlatDepth{ 1.0f };

    // Half the thickness of an edge collider, which has none.
    static constexpr core::f32 kEdgeThickness{ 0.01f };

    // Places are compared in tenths of a millimetre: a body that physics holds still is never quite still.
    static constexpr core::f32 kHashedUnitsPerMetre{ 10'000.0f };

    static constexpr core::usize kTriangleCorners{ 3 };

    using Points = eastl::vector<core::float3>;

    auto NavigationSettings::GetCellSize() const -> core::f32 {
        return eastl::max( mCellSize > 0.0f ? mCellSize : mRadius / kCellsPerRadius, kLeastCellSize );
    }

    auto NavigationSettings::GetCellHeight() const -> core::f32 {
        const auto byWidth{ GetCellSize() * 0.5f };
        return eastl::max( mMostStep > 0.0f ? eastl::min( byWidth, mMostStep / kLevelsPerStep ) : byWidth, kLeastCellSize * 0.5f );
    }

    auto NavigationBounds::Add( const core::float3 &point ) -> void {
        mLow = glm::min( mLow, point );
        mHigh = glm::max( mHigh, point );
    }

    auto NavigationBounds::Overlaps( const NavigationBounds &other ) const -> bool {
        return mLow.x <= other.mHigh.x && mHigh.x >= other.mLow.x && mLow.z <= other.mHigh.z && mHigh.z >= other.mLow.z;
    }

    auto NavigationBounds::IsFinite() const -> bool {
        return !glm::any( glm::isinf( mLow ) ) && !glm::any( glm::isinf( mHigh ) );
    }

    auto NavigationBounds::GetEmpty() -> NavigationBounds {
        return {
            .mLow = core::float3{ kInfinity },
            .mHigh = core::float3{ -kInfinity },
        };
    }

    auto HashNavigation( const core::u64 hash, const void *data, const core::usize size ) -> core::u64 {
        static constexpr core::u64 kSpread{ 0x9E3779B97F4A7C15ull };
        const auto bytes{ ankerl::unordered_dense::hash<std::string_view>{}( std::string_view{ static_cast<const char *>( data ), size } ) };
        return ( hash ^ bytes ) * kSpread + bytes;
    }

    static auto HashPlace( const core::u64 hash, const core::float3 &value ) -> core::u64 {
        const glm::ivec3 rounded{ glm::round( value * kHashedUnitsPerMetre ) };
        return HashNavigation( hash, &rounded, sizeof( rounded ) );
    }

    static auto Place( const NavigationPlacement &placement, const core::float3 &point ) -> core::float3 {
        return placement.mPosition + placement.mRotation * point;
    }

    // The planes around points, and what says whether they moved.
    static auto MakeConvex( const Points &points ) -> NavigationShapeHandle {
        auto planes{ math::BuildConvexHullPlanes( { points.data(), points.size() }, kMostHullPoints, kHullTolerance ) };

        if ( planes.empty() ) {
            return {};
        }

        auto shape{ eastl::make_shared<NavigationShape>() };
        shape->mPlanes = eastl::move( planes );
        shape->mBounds = NavigationBounds::GetEmpty();

        for ( const auto &point: points ) {
            shape->mBounds.Add( point );
            shape->mHash = HashPlace( shape->mHash, point );
        }

        return shape;
    }

    // ---------------------------------------------------------------- 3D

    // Six planes of its own: the hull of points would lose a floor as thin as paper.
    static auto MakeBox( const core::float3 &extents, const core::float3 &offset, const NavigationPlacement &placement ) -> NavigationShapeHandle {
        if ( glm::any( glm::lessThanEqual( extents, core::float3{} ) ) ) {
            return {};
        }

        auto shape{ eastl::make_shared<NavigationShape>() };
        shape->mBounds = NavigationBounds::GetEmpty();

        for ( core::u32 corner{}; corner < 8; ++corner ) {
            const auto point{ extents * core::float3{ corner & 1 ? 1.0f : -1.0f, corner & 2 ? 1.0f : -1.0f, corner & 4 ? 1.0f : -1.0f } };
            shape->mBounds.Add( Place( placement, offset + point ) );
        }

        const auto middle{ Place( placement, offset ) };
        const auto axes{ glm::mat3_cast( placement.mRotation ) };
        shape->mHash = HashPlace( 0, middle );

        for ( core::i32 axis{}; axis < 3; ++axis ) {
            const auto reach{ glm::dot( axes[axis], middle ) };
            shape->mPlanes.emplace_back( axes[axis], extents[axis] + reach );
            shape->mPlanes.emplace_back( -axes[axis], extents[axis] - reach );
            shape->mHash = HashPlace( shape->mHash, axes[axis] * extents[axis] );
        }

        return shape;
    }

    // A ring around the y axis. Its sides touch the circle, so that nothing gets closer than it may.
    static auto AddRing( Points &points, const core::f32 radius, const core::f32 height ) -> void {
        static constexpr core::f32 kStep{ 2.0f * std::numbers::pi_v<core::f32> / static_cast<core::f32>( kRoundSides ) };
        const auto outer{ radius / std::cos( kStep * 0.5f ) };

        for ( core::u32 side{}; side < kRoundSides; ++side ) {
            const auto angle{ kStep * static_cast<core::f32>( side ) };
            points.emplace_back( std::cos( angle ) * outer, height, std::sin( angle ) * outer );
        }
    }

    // Half a ball, its flat side at a height. @param direction 1 for the upper half, -1 for the lower one.
    static auto AddDome( Points &points, const core::f32 radius, const core::f32 height, const core::f32 direction ) -> void {
        for ( core::u32 ring{}; ring < kBallRings; ++ring ) {
            const auto angle{ 0.5f * std::numbers::pi_v<core::f32> * static_cast<core::f32>( ring ) / static_cast<core::f32>( kBallRings ) };
            AddRing( points, radius * std::cos( angle ), height + direction * radius * std::sin( angle ) );
        }

        points.emplace_back( 0.0f, height + direction * radius, 0.0f );
    }

    static auto FinishMatrix( const NavigationPlacement &placement, const core::float3 &offset, const core::float3 &scale ) -> core::float4x4 {
        const auto place{ glm::translate( core::float4x4{ 1.0f }, placement.mPosition ) * glm::mat4_cast( placement.mRotation ) };
        return place * glm::translate( core::float4x4{ 1.0f }, offset ) * glm::scale( core::float4x4{ 1.0f }, scale );
    }

    static auto HashMatrix( core::u64 hash, const core::float4x4 &matrix ) -> core::u64 {
        for ( core::i32 column{}; column < 4; ++column ) {
            hash = HashPlace( hash, core::float3{ matrix[column] } );
        }

        return hash;
    }

    static auto MakeTriangles( const physics::ColliderShapeDescription &collider, const core::float4x4 &toLevel, const asset::ModelHandle &model ) -> NavigationShapeHandle {
        if ( collider.mVertices.empty() || collider.mIndices.empty() ) {
            return {};
        }

        auto shape{ eastl::make_shared<NavigationShape>() };
        shape->mToLevel = toLevel;
        shape->mVertices = collider.mVertices;
        shape->mIndices = collider.mIndices;
        shape->mModel = model;
        shape->mBounds = NavigationBounds::GetEmpty();

        for ( const auto &vertex: collider.mVertices ) {
            shape->mBounds.Add( core::float3{ toLevel * core::float4{ vertex, 1.0f } } );
        }

        shape->mHash = HashMatrix( HashNavigation( 0, collider.mVertices.data(), collider.mVertices.size_bytes() ), toLevel );
        shape->mHash = HashNavigation( shape->mHash, collider.mIndices.data(), collider.mIndices.size_bytes() );
        return shape;
    }

    static auto MakeHeights( const physics::ColliderShapeDescription &collider, const core::float4x4 &toLevel ) -> NavigationShapeHandle {
        if ( !collider.mHeights || collider.mSampleCount < 2 || collider.mHeights->size() != core::usize{ collider.mSampleCount } * collider.mSampleCount ) {
            return {};
        }

        auto low{ kInfinity };
        auto high{ -kInfinity };

        for ( const auto height: *collider.mHeights ) {
            if ( height != physics::kHeightFieldNoCollision ) {
                low = eastl::min( low, height );
                high = eastl::max( high, height );
            }
        }

        if ( low > high ) {
            return {};
        }

        auto shape{ eastl::make_shared<NavigationShape>() };
        shape->mToLevel = toLevel;
        shape->mHeights = collider.mHeights;
        shape->mSampleCount = collider.mSampleCount;
        shape->mBounds = NavigationBounds::GetEmpty();
        const auto side{ static_cast<core::f32>( collider.mSampleCount - 1 ) };

        for ( core::u32 corner{}; corner < 8; ++corner ) {
            const core::float4 point{ corner & 1 ? side : 0.0f, corner & 2 ? high : low, corner & 4 ? side : 0.0f, 1.0f };
            shape->mBounds.Add( core::float3{ toLevel * point } );
        }

        shape->mHash = HashMatrix( collider.mSampleCount, toLevel );
        return shape;
    }

    // Everything under a plane.
    static auto MakeHalfSpace( const core::float3 &normal, const core::f32 distance, const NavigationPlacement &placement ) -> NavigationShapeHandle {
        auto shape{ eastl::make_shared<NavigationShape>() };
        const auto direction{ glm::normalize( placement.mRotation * normal ) };
        const auto plane{ core::float4{ direction, distance + glm::dot( direction, placement.mPosition ) } };
        shape->mPlanes.push_back( plane );
        shape->mBounds = {
            .mLow = core::float3{ -kInfinity },
            .mHigh = core::float3{ kInfinity },
        };

        // A level one ends somewhere.
        static constexpr core::f32 kIsLevel{ 0.9999f };

        if ( direction.y > kIsLevel ) {
            shape->mBounds.mHigh.y = plane.w;
        }

        shape->mHash = HashPlace( HashPlace( 1, direction ), core::float3{ plane.w } );
        return shape;
    }

    // As the physics engines make their shapes from the same description ( JoltShape.cc ).
    auto MakeNavigationShape( const physics::ColliderShapeDescription &collider, const NavigationPlacement &placement, const asset::ModelHandle &model ) -> NavigationShapeHandle {
        MKT_BEGIN_PROFILER();

        const auto scale{ glm::abs( collider.mScale ) };
        const auto offset{ collider.mOffset * collider.mScale };
        const auto round{ eastl::max( scale.x, scale.z ) };
        Points points{};

        switch ( collider.mKind ) {
            case ColliderShapeKind::eBox:
                return MakeBox( collider.mDimensions * scale, offset, placement );

            case ColliderShapeKind::eSphere: {
                const auto radius{ collider.mDimensions.x * eastl::max( round, scale.y ) };
                AddDome( points, radius, 0.0f, 1.0f );
                AddDome( points, radius, 0.0f, -1.0f );
                break;
            }

            case ColliderShapeKind::eCapsule:
            case ColliderShapeKind::eTaperedCapsule: {
                const auto top{ collider.mDimensions.x * round };
                const auto bottom{ collider.mKind == ColliderShapeKind::eCapsule ? top : collider.mDimensions.z * round };
                const auto height{ collider.mDimensions.y * scale.y };
                AddDome( points, top, height, 1.0f );
                AddDome( points, bottom, -height, -1.0f );
                break;
            }

            case ColliderShapeKind::eCylinder:
            case ColliderShapeKind::eTaperedCylinder: {
                const auto top{ collider.mDimensions.x * round };
                const auto bottom{ collider.mKind == ColliderShapeKind::eCylinder ? top : collider.mDimensions.z * round };
                const auto height{ collider.mDimensions.y * scale.y };
                AddRing( points, top, height );
                AddRing( points, bottom, -height );
                break;
            }

            case ColliderShapeKind::eMesh:
                if ( !collider.mIsConvex ) {
                    return MakeTriangles( collider, FinishMatrix( placement, offset, collider.mScale ), model );
                }

                points.reserve( collider.mVertices.size() );

                for ( const auto &vertex: collider.mVertices ) {
                    points.push_back( vertex * collider.mScale );
                }

                break;

            case ColliderShapeKind::eHeightField:
                return MakeHeights( collider, FinishMatrix( placement, offset, collider.mDimensions * scale ) );

            case ColliderShapeKind::ePlane: {
                const auto normal{ collider.mDimensions / collider.mScale };
                const auto length{ glm::length( normal ) };

                if ( !( length > 0.0f ) ) {
                    return {};
                }

                const auto unit{ normal / length };
                return MakeHalfSpace( unit, collider.mPlaneDistance / length + glm::dot( unit, offset ), placement );
            }

            case ColliderShapeKind::eCompound:
            case ColliderShapeKind::ePolygon2D:
            case ColliderShapeKind::eEdge2D:
            case ColliderShapeKind::eRectangles2D:
                return {};
        }

        for ( auto &point: points ) {
            point = Place( placement, point + offset );
        }

        return MakeConvex( points );
    }

    // ---------------------------------------------------------------- 2D

    // A polygon of the XY plane, standing on the ground or being it.
    static auto MakeFlat( const eastl::span<const core::float2> outline, const NavigationPlacement &placement, const bool isGround ) -> NavigationShapeHandle {
        Points points{};
        points.reserve( outline.size() * 2 );

        for ( const auto &corner: outline ) {
            const auto point{ Place( placement, core::float3{ corner, 0.0f } ) };
            points.emplace_back( point.x, isGround ? 0.0f : kFlatHeight, -point.y );
            points.emplace_back( point.x, -kFlatDepth, -point.y );
        }

        const auto convex{ MakeConvex( points ) };

        if ( !convex ) {
            return {};
        }

        auto shape{ eastl::make_shared<NavigationShape>( *convex ) };
        shape->mIsObstacle = !isGround;
        return shape;
    }

    auto MakeFlatRectangle( const core::float2 &low, const core::float2 &high, const NavigationPlacement &placement, const core::float2 &scale, const bool isGround ) -> NavigationShapeHandle {
        const eastl::array<core::float2, 4> outline{
            low * scale,
            core::float2{ high.x, low.y } * scale,
            high * scale,
            core::float2{ low.x, high.y } * scale,
        };

        return MakeFlat( { outline.data(), outline.size() }, placement, isGround );
    }

    auto AddFlatShapes( const physics::ColliderShapeDescription &collider, const NavigationPlacement &placement, eastl::vector<NavigationShapeHandle> &shapes ) -> void {
        const core::float2 scale{ collider.mScale };
        const auto offset{ core::float2{ collider.mOffset } * scale };
        eastl::vector<core::float2> outline{};

        const auto add = [&] {
            for ( auto &point: outline ) {
                point += offset;
            }

            if ( auto shape{ MakeFlat( { outline.data(), outline.size() }, placement, false ) } ) {
                shapes.push_back( eastl::move( shape ) );
            }

            outline.clear();
        };

        // The sides touch the circle, as those of round bodies do.
        const auto addCircle = [&outline]( const core::float2 &middle, const core::f32 radius ) {
            static constexpr core::f32 kStep{ 2.0f * std::numbers::pi_v<core::f32> / static_cast<core::f32>( kRoundSides ) };
            const auto outer{ radius / std::cos( kStep * 0.5f ) };

            for ( core::u32 side{}; side < kRoundSides; ++side ) {
                const auto angle{ kStep * static_cast<core::f32>( side ) };
                outline.push_back( middle + outer * core::float2{ std::cos( angle ), std::sin( angle ) } );
            }
        };

        switch ( collider.mKind ) {
            case ColliderShapeKind::eBox: {
                const auto half{ core::float2{ collider.mDimensions } * glm::abs( scale ) };
                outline = { -half, core::float2{ half.x, -half.y }, half, core::float2{ -half.x, half.y } };
                add();
                break;
            }

            case ColliderShapeKind::eSphere:
                addCircle( {}, collider.mDimensions.x * eastl::max( glm::abs( scale.x ), glm::abs( scale.y ) ) );
                add();
                break;

            // A negative half height lies down.
            case ColliderShapeKind::eCapsule: {
                const bool isUpright{ collider.mDimensions.y >= 0.0f };
                const auto length{ glm::abs( collider.mDimensions.y ) };
                const auto reach{ ( isUpright ? core::float2{ 0.0f, length } : core::float2{ length, 0.0f } ) * scale };
                const auto radius{ collider.mDimensions.x * glm::abs( isUpright ? scale.x : scale.y ) };
                addCircle( reach, radius );
                addCircle( -reach, radius );
                add();
                break;
            }

            case ColliderShapeKind::ePolygon2D:
                for ( const auto &point: collider.mPoints2D ) {
                    outline.push_back( point * scale );
                }

                add();
                break;

            case ColliderShapeKind::eEdge2D: {
                const auto count{ collider.mPoints2D.size() };

                for ( core::usize index{}; index + ( collider.mLoop ? 0 : 1 ) < count; ++index ) {
                    const auto from{ collider.mPoints2D[index] * scale };
                    const auto to{ collider.mPoints2D[( index + 1 ) % count] * scale };
                    const auto length{ glm::length( to - from ) };

                    if ( length > kEdgeThickness ) {
                        const auto along{ ( to - from ) / length };
                        const auto across{ core::float2{ -along.y, along.x } * kEdgeThickness };
                        outline = { from - across, to - across, to + across, from + across };
                        add();
                    }
                }

                break;
            }

            case ColliderShapeKind::eRectangles2D:
                for ( core::usize index{}; index + 1 < collider.mPoints2D.size(); index += 2 ) {
                    if ( auto shape{ MakeFlatRectangle( collider.mPoints2D[index], collider.mPoints2D[index + 1], placement, scale, false ) } ) {
                        shapes.push_back( eastl::move( shape ) );
                    }
                }

                break;

            default:
                break;
        }
    }
}// namespace mikoto::navigation
