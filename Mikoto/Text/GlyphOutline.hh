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

#ifndef MIKOTO_TEXT_GLYPH_OUTLINE_HH
#define MIKOTO_TEXT_GLYPH_OUTLINE_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::text {

    class FontFace;

    /** A glyph's shape as closed polygons in ems, its curves cut into straight pieces. */
    struct GlyphOutline {
        eastl::vector<eastl::vector<core::float2>> mContours{};
    };

    MKT_NODISCARD auto ReadGlyphOutline( FontFace &face, core::u32 codepoint ) -> GlyphOutline;

    /** How a letter becomes solid. Lengths are in ems. */
    struct GlyphMeshShape {
        core::f32 mDepth{}; /**< 0 for the flat front alone */
        core::f32 mBevel{};

        auto operator==( const GlyphMeshShape & ) const -> bool = default;
    };

    /** A vertex of a solid letter. */
    struct GlyphMeshVertex {
        core::float3 mPosition{};
        core::float3 mNormal{};
        core::float3 mTangent{};
        core::float2 mUv{};
    };

    /** The front, the side or the bevel of a solid letter. */
    struct GlyphMeshPart {
        eastl::vector<GlyphMeshVertex> mVertices{};
        eastl::vector<core::u32> mIndices{};
    };

    /**
     * A letter as a mesh, standing on its back: the back lies in the text's plane, the front towards the
     * reader ( +z ) at the depth. Triangles turn counterclockwise.
     */
    struct GlyphMesh {
        GlyphMeshPart mFront{}; /**< the front with its bevel, and the back */
        GlyphMeshPart mSides{};
    };

    MKT_NODISCARD auto BuildGlyphMesh( const GlyphOutline &outline, const GlyphMeshShape &shape ) -> GlyphMesh;
}// namespace mikoto::text

#endif// MIKOTO_TEXT_GLYPH_OUTLINE_HH
