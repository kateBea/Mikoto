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


#ifndef MIKOTO_ASSETS_MESH_GEOMETRY_HH
#define MIKOTO_ASSETS_MESH_GEOMETRY_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/Importer.hh>

namespace mikoto::asset {

    /** The vertices of a mesh, a list for each thing they have. What the file doesn't bring stays empty. */
    struct MeshGeometry {
        eastl::vector<core::u32> mIndices{};

        eastl::vector<core::float3> mPositions{};
        eastl::vector<core::float3> mNormals{};
        eastl::vector<core::float4> mColors{};
        eastl::vector<core::float2> mUv0{};
        eastl::vector<core::float2> mUv1{};

        eastl::vector<core::uint4> mJoints0{};
        eastl::vector<core::float4> mWeights0{};
        eastl::vector<core::uint4> mJoints1{};
        eastl::vector<core::float4> mWeights1{};

        /** For the vertices above, as long as nobody joins or splits them without these. */
        eastl::vector<renderer::MorphTarget> mMorphTargets{};
    };

    /** What is known about a mesh before it is read. */
    struct MeshGeometrySize {
        core::usize mVertices{};
        core::usize mTriangles{};
        bool mHasUv{ true };
        bool mHasMorphTargets{};
    };

    /**
     * Where the vertices of a model's meshes come from, one mesh at a time: a model as a whole may not fit into memory.
     * Any thread may read.
     */
    class IMeshGeometrySource {
    public:
        /** @param node One of ModelDataDescription::mMeshNodes that owns its geometry. */
        MKT_NODISCARD virtual auto GetSize( core::usize node ) const -> MeshGeometrySize = 0;
        MKT_NODISCARD virtual auto Read( core::usize node ) const -> MeshGeometry = 0;

        virtual ~IMeshGeometrySource() = default;
    };

    /**
     * Gives the vertices that @p places names to the morph targets, after vertices were split.
     * @param places For each new vertex, which one it was.
     */
    auto SplitMorphTargets( eastl::vector<renderer::MorphTarget> &targets, eastl::span<const core::u32> places ) -> void;

    /**
     * Gives the morph targets the numbers their vertices have after they were joined or sorted.
     * @param remap For each old vertex its new number, or all ones for one that is gone.
     */
    auto RemapMorphTargets( eastl::vector<renderer::MorphTarget> &targets, eastl::span<const core::u32> remap ) -> void;

    /** A number for each vertex that is the same where all targets move two vertices alike. */
    MKT_NODISCARD auto HashMorphTargets( const eastl::vector<renderer::MorphTarget> &targets, core::usize vertexCount ) -> eastl::vector<core::u64>;

    /** The same vertices, each in one piece. What the geometry doesn't have gets its usual value. */
    MKT_NODISCARD auto GetVertices( const MeshGeometry &geometry ) -> eastl::vector<VertexDescription_Std430Alignment>;

    /**
     * Calculates a mesh's normals: the mean of the triangles that meet at a corner, larger ones counting more. Where an
     * edge stays hard its vertices are split.
     */
    auto CalculateNormals( MeshGeometry &geometry, const MissingNormals &settings ) -> void;

    /** Makes vertices that are the same in everything one. */
    auto MergeVertices( MeshGeometry &geometry ) -> void;
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_MESH_GEOMETRY_HH
