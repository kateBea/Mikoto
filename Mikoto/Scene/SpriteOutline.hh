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

#ifndef MIKOTO_SCENE_SPRITE_OUTLINE_HH
#define MIKOTO_SCENE_SPRITE_OUTLINE_HH

#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::asset {
    struct MeshNodeDescription;
}

namespace mikoto::scene {

    /** A straight piece of a flat shape's outline. The shape is on its left, with Y up. */
    struct OutlineEdge {
        core::float2 mStart{};
        core::float2 mEnd{};

        auto operator==( const OutlineEdge & ) const -> bool = default;
    };

    /** The outline of the solid cells of a grid, in cells, as few pieces as there are. Cells count to the right and up. */
    MKT_NODISCARD auto FindCellOutline( const core::int2 &size, const eastl::function<bool( const core::int2 & )> &isSolid ) -> eastl::vector<OutlineEdge>;

    /** The outline of a shape from its corners, counterclockwise. */
    MKT_NODISCARD auto MakeOutline( eastl::span<const core::float2> corners ) -> eastl::vector<OutlineEdge>;

    /**
     * Walls on an outline, from Z 0 to 1, that only show their inner sides. Light comes in through the near wall and is stopped
     * by the far one: what is inside stays lit, and what is behind lies in shadow.
     */
    MKT_NODISCARD auto MakeShadowWalls( eastl::span<const OutlineEdge> outline ) -> asset::MeshNodeDescription;

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SPRITE_OUTLINE_HH
