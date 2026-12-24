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

#ifndef MIKOTO_RENDERER_CORE_MESH_RENDER_DATA_HH
#define MIKOTO_RENDERER_CORE_MESH_RENDER_DATA_HH

#include <EASTL/span.h>
#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/ReferenceCounted.hh>

namespace mikoto::asset {
    struct VertexDescription_Std430Alignment;
}// namespace mikoto::asset

namespace mikoto::renderer {

    /** Order shared with GeometryMeshRecord stream offsets and the packed mesh upload. */
    enum class MeshStream : core::u32 {
        Position = 0,
        Normal = 1,
        Color = 2,
        UV0 = 3,
        UV1 = 4,
        Joints0 = 5,
        Weights0 = 6,
        Joints1 = 7,
        Weights1 = 8,
        Count = 9
    };
    inline constexpr core::usize kMeshStreamCount{ static_cast<core::usize>( MeshStream::Count ) };

    /**
     * Shared with MeshletDebug_Helpers.slang. Byte-sized local triangle indices
     * address at most 64 vertices; 124 triangles fit both Vulkan and D3D12 limits.
     */
    inline constexpr core::u32 kMeshletMaxVertices{ 64 };
    inline constexpr core::u32 kMeshletMaxTriangles{ 124 };

    /** A meshlet's ranges and bounds. */
    struct MeshletDescription {
        core::u32 mVertexOffset{};
        core::u32 mTriangleOffset{};
        core::u32 mVertexCount{};
        core::u32 mTriangleCount{};
        core::float4 mBoundsCenter{};
        core::float4 mBoundsExtent{};
    };

    /** A meshlet's triangle and which triangle of the mesh it was. */
    struct MeshletTriangle {
        core::u32 mVertexIndices{};
        core::u32 mOriginalTriangle{};
    };

    /** A mesh cut into meshlets, ready to upload. */
    struct MeshletStreams {
        core::u64 mDescriptions{};
        core::u64 mVertices{};
        core::u64 mTriangles{};
        core::u64 mTriangleMeshletIds{};
        core::u32 mCount{};
    };

    /** A simpler version of the mesh for shadows, and how far it is off in meters. */
    struct ShadowLod {
        core::u32 mFirstIndex{};
        core::u32 mIndexCount{};
        core::f32 mError{}; /**< Object-space position error relative to the original mesh. */
    };

    // Immutable upload source shared by instances and renderers. Attribute arrays
    // are packed once at import, rather than deinterleaved on the render thread.
    // Retaining CPU data allows a renderer/device to rebuild its arena without
    // reading device-local mesh buffers back to the CPU.
    /** Everything MeshRenderData builds from its vertices, as stored by a cooked model. */
    struct MeshRenderDataParts {
        // Meshlets.
        MeshletStreams mMeshlets{};
        MeshletStreams mOrderedMeshlets{};
        eastl::vector<core::ubyte> mMeshletData{};

        // Indices, and lower detail for shadows.
        eastl::vector<core::u32> mIndices{};
        eastl::vector<core::u32> mShadowIndices{};
        eastl::vector<ShadowLod> mShadowLods{};

        // Vertex streams, and where each starts.
        eastl::vector<core::ubyte> mAttributes{};
        eastl::array<core::u64, kMeshStreamCount> mOffsets{};

        core::float3 mSortCenter{};
        core::float3 mBoundsExtent{};

        core::u64 mTopologyHash{};
        core::u32 mVertexCount{};
        bool mSkinned{};
    };

    /** A mesh as the renderer keeps it: packed attributes, indices, meshlets and shadow versions. */
    class MeshRenderData final : public core::ReferenceCounted<MeshRenderData>, public core::RevisionTracked {
    public:
        MeshRenderData( eastl::span<const asset::VertexDescription_Std430Alignment> vertices,
                        eastl::span<const core::u32> indices, bool skinned );
        /** Private runtime copy for deformable instances; imported mesh sources stay shared. */
        explicit MeshRenderData( const MeshRenderData& source );
        /** Restores data built earlier, without building meshlets or shadow levels again. */
        explicit MeshRenderData( MeshRenderDataParts&& parts );

        /** Publish local-space soft-body positions and rebuild area-weighted normals/bounds. */
        auto UpdatePositions( eastl::span<const core::float3> positions ) -> void;

        MKT_NODISCARD auto GetMeshletStreams() const -> const MeshletStreams &;
        /** Consecutive original triangles with shared vertices. Triangle records
         *  are packed uint32 indices; the optimized stream uses MeshletTriangle.
         *  Both refer into GetMeshletData(); ordered streams have no ID sidecar.
         */
        MKT_NODISCARD auto GetOrderedMeshletStreams() const -> const MeshletStreams &;
        MKT_NODISCARD auto GetMeshletData() const -> eastl::span<const core::ubyte>;
        MKT_NODISCARD auto GetAttributes() const -> eastl::span<const core::ubyte>;
        MKT_NODISCARD auto GetIndices() const -> eastl::span<const core::u32>;
        /** Gets immutable position-only indices, shared by every caster and view.
         * @return Shadow LOD indices referencing the original position stream.
         */
        MKT_NODISCARD auto GetShadowIndices() const -> eastl::span<const core::u32>;
        /** Gets the available rigid, opaque shadow levels.
         * @return Original-to-coarsest levels; empty for skinned/deformed meshes.
         */
        MKT_NODISCARD auto GetShadowLods() const -> eastl::span<const ShadowLod>;
        /** Selects a level using the light projection rather than camera distance.
         * @param localToClip Object-space to light clip-space transform.
         * @param resolution Shadow-map width in texels.
         * @param maximumError Maximum projected position error in texels; zero keeps level zero.
         * @return Coarsest acceptable level, or zero near a perspective clip singularity.
         */
        MKT_NODISCARD auto GetShadowLod( const core::float4x4 &localToClip, core::u32 resolution, core::f32 maximumError ) const -> core::u32;
        MKT_NODISCARD auto GetVertexCount() const -> core::u32;
        /** Immutable index ordering, computed once and shared by runtime deformation copies. */
        MKT_NODISCARD auto GetTopologyHash() const -> core::u64;
        MKT_NODISCARD auto GetOffsets() const -> const eastl::array<core::u64, kMeshStreamCount> &;
        MKT_NODISCARD auto GetSortCenter() const -> core::float3;
        MKT_NODISCARD auto GetBoundsExtent() const -> core::float3;
        MKT_NODISCARD auto IsSkinned() const -> bool;

        ~MeshRenderData() override = default;

    private:
        // [Internal usage]
        auto UpdateMeshletBounds( eastl::span<const core::float3> positions ) -> void;
        auto BuildMeshlets( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void;
        auto BuildShadowLods( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void;

    private:
        // Meshlets.
        MeshletStreams mMeshlets{};
        MeshletStreams mOrderedMeshlets{};
        eastl::vector<core::ubyte> mMeshletData{};

        // Indices, and lower detail for shadows.
        eastl::vector<core::u32> mIndices{};
        eastl::vector<core::u32> mShadowIndices{};
        eastl::vector<ShadowLod> mShadowLods{};

        // Vertex streams, and where each starts.
        eastl::vector<core::ubyte> mAttributes{};
        eastl::array<core::u64, kMeshStreamCount> mOffsets{};

        core::float3 mSortCenter{};
        core::float3 mBoundsExtent{};

        core::u64 mTopologyHash{};
        core::u32 mVertexCount{};
        bool mSkinned{};
    };
    using MeshRenderDataHandle = core::RefConst<MeshRenderData>;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_MESH_RENDER_DATA_HH
