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

#ifndef MIKOTO_NAVIGATION_NAVIGATION_LEVEL_HH
#define MIKOTO_NAVIGATION_NAVIGATION_LEVEL_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Physics/Shape.hh>

namespace mikoto::navigation {

    /** How large the ones are that walk on a surface, and what they get over. */
    struct NavigationSettings {
        // Of a walker, in metres.
        core::f32 mRadius{ 0.4f };
        core::f32 mHeight{ 1.8f };

        core::f32 mMostSlope{ 45.0f }; /**< degrees */
        core::f32 mMostStep{ 0.4f };

        /** How finely the level is looked at, in metres; 0 takes a fourth of the radius. */
        core::f32 mCellSize{};

        MKT_NODISCARD auto GetCellSize() const -> core::f32;
        MKT_NODISCARD auto GetCellHeight() const -> core::f32;

        MKT_NODISCARD auto operator==( const NavigationSettings & ) const -> bool = default;
    };

    /** A box along the axes. */
    struct NavigationBounds {
        core::float3 mLow{};
        core::float3 mHigh{};

        auto Add( const core::float3 &point ) -> void;

        /** Whether the two touch, seen from above. */
        MKT_NODISCARD auto Overlaps( const NavigationBounds &other ) const -> bool;
        MKT_NODISCARD auto IsFinite() const -> bool;

        /** Nothing yet: the first point is all of it. */
        MKT_NODISCARD static auto GetEmpty() -> NavigationBounds;

        MKT_NODISCARD auto operator==( const NavigationBounds & ) const -> bool = default;
    };

    /**
     * What stands in the way or can be stood on, in the space of the level: metres, y is up, and near the middle of it.
     * It is one of three: a convex body, triangles, or the heights of a ground. Immutable, so workers read it.
     */
    struct NavigationShape {
        NavigationBounds mBounds{};
        core::u64 mHash{}; /**< of everything but the heights, which are compared piece by piece */

        /** A convex body is where dot( n, p ) <= d for each of its planes ( n, d ). */
        eastl::vector<core::float4> mPlanes{};
        bool mIsObstacle{}; /**< nobody stands on it, however flat it is */

        // Triangles with their front to the outside, or a square of heights, and where they are.
        core::float4x4 mToLevel{ 1.0f };
        eastl::span<const core::float3> mVertices{};
        eastl::span<const core::u32> mIndices{};
        eastl::shared_ptr<const eastl::vector<core::f32>> mHeights{};
        core::u32 mSampleCount{}; /**< along a side */

        asset::ModelHandle mModel{}; /**< keeps the triangles */

        MKT_NODISCARD auto HasTriangles() const -> bool { return !mIndices.empty(); }
        MKT_NODISCARD auto HasHeights() const -> bool { return mHeights != nullptr; }
    };

    using NavigationShapeHandle = eastl::shared_ptr<const NavigationShape>;

    /** Where a collider is, from its own space to the level's. */
    struct NavigationPlacement {
        core::float3 mPosition{};
        core::quat mRotation{ 1, 0, 0, 0 };
    };

    /** Continues a hash with bytes. */
    MKT_NODISCARD auto HashNavigation( core::u64 hash, const void *data, core::usize size ) -> core::u64;

    /**
     * A collider of a 3D world. Nothing for one that cannot be read: without a volume, or a compound, which is its parts.
     * @param model Keeps the triangles of a mesh that is not convex.
     */
    MKT_NODISCARD auto MakeNavigationShape( const physics::ColliderShapeDescription &collider, const NavigationPlacement &placement, const asset::ModelHandle &model ) -> NavigationShapeHandle;

    /**
     * A collider of a 2D world, whose XY plane lies flat in the level: what was up is away ( -Z ). It stands on the ground.
     * @param shapes Gets a shape for each part of it.
     */
    auto AddFlatShapes( const physics::ColliderShapeDescription &collider, const NavigationPlacement &placement, eastl::vector<NavigationShapeHandle> &shapes ) -> void;

    /**
     * A rectangle of a 2D world.
     * @param isGround Whether it can be walked on, or stands in the way.
     */
    MKT_NODISCARD auto MakeFlatRectangle( const core::float2 &low, const core::float2 &high, const NavigationPlacement &placement, const core::float2 &scale, bool isGround ) -> NavigationShapeHandle;
}// namespace mikoto::navigation

#endif// MIKOTO_NAVIGATION_NAVIGATION_LEVEL_HH
