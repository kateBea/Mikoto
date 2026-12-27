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


#ifndef MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_MESH_BUILDER_HH
#define MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_MESH_BUILDER_HH

#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/Importer.hh>
#include <Assets/MeshGeometry.hh>

#include <Renderer/VirtualGeometry/VirtualMesh.hh>

namespace mikoto::renderer {

    /** Values that lie in memory at even distances: a list of their own, or a part of whole vertices. May be empty. */
    template<typename Value>
    class VertexView {
    public:
        VertexView() = default;

        VertexView( const eastl::vector<Value> &values )
            : VertexView{ values.empty() ? nullptr : values.data(), sizeof( Value ) } {
        }

        VertexView( const Value *first, const core::usize stride )
            : mFirst{ reinterpret_cast<const core::ubyte *>( first ) },
              mStride{ stride } {
        }

        MKT_NODISCARD auto IsEmpty() const -> bool { return mFirst == nullptr; }

        /** The value of a vertex, or @p otherwise when there are none. */
        MKT_NODISCARD auto Get( const core::usize vertex, const Value &otherwise = {} ) const -> Value {
            return IsEmpty() ? otherwise : *reinterpret_cast<const Value *>( mFirst + vertex * mStride );
        }

    private:
        const core::ubyte *mFirst{};
        core::usize mStride{};
    };

    /** Triangles to make clusters from. Belongs to whoever made it. */
    struct VirtualMeshGeometry {
        eastl::span<const core::u32> mIndices{};
        core::usize mVertexCount{};

        VertexView<core::float3> mPositions{};
        VertexView<core::float3> mNormals{};
        VertexView<core::float4> mColors{};
        VertexView<core::float2> mUv0{};
        VertexView<core::float2> mUv1{};
    };

    MKT_NODISCARD auto GetVirtualGeometry( const asset::MeshGeometry &geometry ) -> VirtualMeshGeometry;
    MKT_NODISCARD auto GetVirtualGeometry( eastl::span<const asset::VertexDescription_Std430Alignment> vertices, eastl::span<const core::u32> indices ) -> VirtualMeshGeometry;

    /** How a mesh's material cuts it out. */
    struct VirtualMeshCutout {
        bool mIsCutout{}; /**< leaves and the like: what is left of them grows, so that they cover as much */

        /** Whether the material keeps a point, by its texture coordinates; none keeps all. */
        eastl::function<bool( const core::float2 &uv0, const core::float2 &uv1 )> mIsKept{};
    };

    /** What the ordinary version of a mesh made of building blocks has at most. */
    inline constexpr core::usize kOrdinaryTriangles{ 500'000 };

    /** A mesh as clusters, and once more as an ordinary one for all that doesn't draw clusters: picking, physics, rays. */
    struct BuiltVirtualMesh {
        core::Ref<VirtualMesh> mMesh{}; /**< none when it is too small or too large; then the rest is empty as well */

        // The ordinary one, lighter where the whole has too many triangles.
        eastl::vector<asset::VertexDescription_Std430Alignment> mVertices{};
        eastl::vector<core::u32> mIndices{};
    };

    /**
     * Cuts a mesh into clusters, joins neighbors into groups, simplifies each group to half with its border kept, and
     * goes on with the result until one group is left ( Karis and others, "Nanite: A Deep Dive", 2021 ).
     * https://advances.realtimerendering.com/s2021/Karis_Nanite_SIGGRAPH_Advances_2021_final.pdf
     *
     * Crowns and the like lose what they cover that way. From the level on where a tenth of it is gone, voxels take
     * over ( SurfaceVoxels.hh ).
     *
     * @param ordinaryTriangles How many triangles the ordinary version may have; none leaves it out.
     * @return Nothing for meshes that are too small or too large for it.
     */
    MKT_NODISCARD auto BuildVirtualMesh( const VirtualMeshGeometry &geometry, const VirtualMeshCutout &cutout, core::usize ordinaryTriangles = 0 ) -> BuiltVirtualMesh;

    /** A mesh that stands in a larger one many times. */
    struct VirtualBlock {
        VirtualMeshGeometry mGeometry{};
        eastl::vector<core::float4x4> mPlaces{};
    };

    /**
     * Clusters for a mesh that is made of blocks which repeat, such as the branches of a tree: each block is cut and
     * simplified once, and stored once. Far away its parts become voxels, which know no parts any more.
     *
     * @param rest What stands there once, in the mesh's space; may be empty.
     */
    MKT_NODISCARD auto BuildVirtualAssembly( const VirtualMeshGeometry &rest, eastl::span<const VirtualBlock> blocks, const VirtualMeshCutout &cutout, core::usize ordinaryTriangles = kOrdinaryTriangles ) -> BuiltVirtualMesh;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_MESH_BUILDER_HH
