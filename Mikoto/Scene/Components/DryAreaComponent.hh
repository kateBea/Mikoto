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

#ifndef MIKOTO_SCENE_COMPONENTS_DRY_AREA_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_DRY_AREA_COMPONENT_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class World;

    /**
     * A convex shape as slabs: for each direction, how far it reaches down and up along it. Thirteen
     * directions ( the axes, the edges' and the corners' ) fit a hull closely, and a point or a ray is
     * tested with a few dot products. Keep the directions in sync with base/WaterDry_Helpers.slang.
     */
    struct SlabShape {
        static constexpr core::usize kDirectionCount{ 13 };
        static constexpr core::f32 kUnbounded{ 1e9f };

        eastl::array<core::float2, kDirectionCount> mSlabs{};

        MKT_NODISCARD auto Contains( const core::float3 &point ) const -> bool;

        MKT_NODISCARD static auto FromBox( const core::float3 &halfExtents ) -> SlabShape;
        /** Around @p points, @p margin metres inside them; empty when there are none. */
        MKT_NODISCARD static auto FromPoints( eastl::span<const core::float3> points, core::f32 margin ) -> SlabShape;
    };

    /** What keeps the water out. */
    enum class DryAreaShape : core::u32 {
        eBox,
        eMesh, /**< a convex shape around the actor's own mesh */
        eCount
    };

    /**
     * A place water stays out of, which moves with its actor: a boat's hull, a submarine, a cellar below
     * sea level. The water's surface, its underwater look and buoyancy all stop at it.
     */
    struct DryAreaComponent {
        DryAreaShape mShape{ DryAreaShape::eBox };
        core::float3 mHalfExtents{ 1.0f }; /**< eBox: metres, in the actor's own space. */
        core::f32 mMargin{ .05f };        /**< eMesh: how far inside the mesh the area ends. */
        bool mEnabled{ true };
    };

    /** The shape an area was found to have; kept by the water system. */
    struct DryAreaState {
        SlabShape mShape{};
        const void *mMesh{};
        core::f32 mMargin{};
    };

    /** A dry area as it is this frame, for everyone who asks whether a place is dry. */
    struct DryArea {
        entt::entity mEntity{ entt::null };
        core::float4x4 mWorldToLocal{ 1.0f };
        SlabShape mShape{};

        MKT_NODISCARD auto Contains( const core::float3 &position ) const -> bool;
    };

    auto UpdateDryAreas( World &world ) -> void;

    /** Every active dry area. */
    MKT_NODISCARD auto GetDryAreas( const World &world ) -> eastl::vector<DryArea>;
    /** @param body Its own areas don't count, nor those of its children: a hull floats although it is
     * dry inside. */
    MKT_NODISCARD auto IsInDryArea( const World &world, const core::float3 &position, entt::entity body = entt::null ) -> bool;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_DRY_AREA_COMPONENT_HH
