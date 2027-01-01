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

#ifndef MIKOTO_GRAPHICS_MODULES_MORPH_TARGETS_HH
#define MIKOTO_GRAPHICS_MODULES_MORPH_TARGETS_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::graphics {

    /** How far a morph target moves one vertex. */
    struct MorphDelta {
        core::u32 mVertex{};
        core::float3 mPosition{};
        core::float3 mNormal{};
    };

    /** Another shape of a mesh, such as closed eyes, as a file brings it: only the vertices that it moves. */
    struct MorphTarget {
        eastl::string mName{};
        core::f32 mWeight{}; /**< how much of it the model shows by itself */
        eastl::vector<MorphDelta> mDeltas{};
    };

    /** What MorphTargets is made of, as stored by a cooked model. */
    struct MorphTargetParts {
        eastl::vector<eastl::string> mNames{};
        eastl::vector<core::f32> mWeights{};
        eastl::vector<core::f32> mReaches{};
        eastl::vector<core::ubyte> mData{};
    };

    /**
     * The morph targets of a mesh, packed the way GeometryDeform_Comp.slang reads them: for every vertex the targets that
     * move it. A vertex that none of them moves costs one row, and nothing else.
     */
    class MorphTargets final {
    public:
        explicit MorphTargets( eastl::span<const MorphTarget> targets, core::u32 vertexCount );
        /** Restores what was packed earlier. */
        explicit MorphTargets( MorphTargetParts &&parts );

        MKT_NODISCARD auto GetCount() const -> core::usize;
        MKT_NODISCARD auto GetNames() const -> eastl::span<const eastl::string>;
        /** How much of each the model shows by itself. */
        MKT_NODISCARD auto GetWeights() const -> eastl::span<const core::f32>;
        /** How far each moves a vertex at most, in the mesh's units. */
        MKT_NODISCARD auto GetReaches() const -> eastl::span<const core::f32>;
        /** -1 without one of the name. */
        MKT_NODISCARD auto Find( eastl::string_view name ) const -> core::i32;
        MKT_NODISCARD auto GetData() const -> eastl::span<const core::ubyte>;

        /** Whether the data can belong to a mesh with this many vertices. */
        MKT_NODISCARD auto IsValidFor( core::u32 vertexCount ) const -> bool;

        /** Moves the vertices on the processor, for what can't read the packed data. @param weights One for each target. */
        auto Apply( eastl::span<const core::f32> weights, eastl::span<core::float3> positions, eastl::span<core::float3> normals ) const -> void;

    private:
        // [Internal usage]
        auto NumberNames() -> void;

    private:
        MorphTargetParts mParts{};
        ankerl::unordered_dense::map<eastl::string, core::i32> mNumbers{}; /**< by name; the first of a name counts */
    };
}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_MODULES_MORPH_TARGETS_HH
