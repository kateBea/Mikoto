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

#ifndef MIKOTO_EDITOR_SURFACE_PICK_HH
#define MIKOTO_EDITOR_SURFACE_PICK_HH

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>

#include <entt/entity/entity.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::editor {

    /** The surface under the mouse. */
    struct SurfaceHit {
        core::float3 mPosition{};
        core::float3 mNormal{}; /**< unit length, facing the ray's origin */
        core::f32 mDistance{};
        entt::entity mEntity{ entt::null };
    };

    /**
     * The nearest surface a ray meets, for placing things on it ( decals ). Meshes are tested
     * triangle by triangle on the CPU, after their bounds; physics colliders ( terrain, collision
     * shapes ) answer where no mesh does. Skinned meshes are tested in their bind pose. Actors in
     * @p ignore ( by id ) are looked through, as an actor being placed looks through itself.
     *
     * Triangles: Moller and Trumbore, "Fast, Minimum Storage Ray/Triangle Intersection", 1997.
     * https://www.graphics.cornell.edu/pubs/1997/MT97.pdf
     */
    MKT_NODISCARD auto PickSurface( scene::World &world, const core::float3 &origin, const core::float3 &direction,
        core::f32 maxDistance, eastl::span<const core::u64> ignore = {} ) -> eastl::optional<SurfaceHit>;

    /** A world point's place on screen in pixels; false when it is behind the eye. */
    using ScreenProjection = eastl::function<bool( const core::float3 &point, core::float2 &screen )>;

    /**
     * The mesh vertex of the actors in @p actors ( by id ) that shows nearest @p mouse on screen,
     * within @p radius pixels, in world space ( skinned meshes in their bind pose ). For vertex
     * snapping: every vertex is projected, so pass only the actors in play.
     */
    MKT_NODISCARD auto FindNearestVertex( scene::World &world, eastl::span<const core::u64> actors, const ScreenProjection &project,
        const core::float2 &mouse, core::f32 radius ) -> eastl::optional<core::float3>;

    /** Rotation that puts a decal on a surface: its +Y along @p normal ( it projects along -Y ),
     * its X along @p right made perpendicular to the normal, so the image reads upright from there. */
    MKT_NODISCARD auto GetSurfaceRotation( const core::float3 &normal, const core::float3 &right ) -> core::quat;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_SURFACE_PICK_HH
