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
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/ReferenceCounted.hh>

#include <Renderer/Core/MorphTargets.hh>
#include <Renderer/VirtualGeometry/VirtualMesh.hh>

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

    /** Bytes per vertex of each stream. float3 streams deliberately use 12-byte elements: shaders load
     * three scalars, avoiding std430's 16-byte array stride for float3 pointers. */
    inline constexpr eastl::array<core::usize, kMeshStreamCount> kMeshStreamStrides{ 12, 12, 16, 8, 8, 16, 16, 16, 16 };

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

    /** One level of detail: a simpler version of the mesh over the same vertices. */
    struct MeshLod {
        core::u32 mFirstIndex{}; /**< in the level indices */
        core::u32 mIndexCount{};
        core::f32 mError{};      /**< How far its surface or texture may be off, in the mesh's units. */
        core::f32 mScreenHeight{}; /**< Drawn below this share of the view's height; 0 follows the error. */

        core::u32 mFirstMeshlet{};
        core::u32 mMeshletCount{};
    };

    /** Levels of detail of one mesh: as many as a draw entry's top bits can name. */
    inline constexpr core::usize kMeshMaxLods{ 8 };

    /** How a model's meshes choose among their levels. */
    enum class MeshLodMode : core::u32 {
        eAutomatic, /**< by the error a level makes on the screen */
        eCustom,    /**< by the heights set by hand */
        eNone,      /**< always the full mesh */
        eCount,
    };

    /** A model's say in its levels of detail, saved beside it ( asset::ImportConfiguration ). */
    struct MeshLodSettings {
        MeshLodMode mMode{ MeshLodMode::eAutomatic };
        core::f32 mQuality{ 1.0f }; /**< automatic: how many times stricter than the renderer asks */

        /** Custom: level i is drawn below entry i of the view's height; entry 0 is not used. */
        eastl::array<core::f32, kMeshMaxLods> mScreenHeights{};

        MKT_NODISCARD auto operator==( const MeshLodSettings & ) const -> bool = default;
    };

    /** What a mesh is made of, which decides how it gets simpler. */
    enum class MeshKind : core::u32 {
        eSolid,
        eCards, /**< loose pieces of alpha-tested leaves: fewer and larger, never bent */
    };

    /** A level that came with the file instead of being made here. */
    struct MeshLevelSource {
        eastl::span<const asset::VertexDescription_Std430Alignment> mVertices{};
        eastl::span<const core::u32> mIndices{};
    };

    // Immutable upload source shared by instances and renderers. Attribute arrays
    // are packed once at import, rather than deinterleaved on the render thread.
    // Retaining CPU data allows a renderer/device to rebuild its arena without
    // reading device-local mesh buffers back to the CPU.
    /** Everything MeshRenderData builds from its vertices, as stored by a cooked model. */
    struct MeshRenderDataParts {
        // Meshlets.
        MeshletStreams mMeshlets{};
        eastl::vector<core::ubyte> mMeshletData{};

        // Indices, and those of the levels of detail.
        eastl::vector<core::u32> mIndices{};
        eastl::vector<core::u32> mLodIndices{};
        eastl::vector<MeshLod> mLods{};

        // Vertex streams, and where each starts.
        eastl::vector<core::ubyte> mAttributes{};
        eastl::array<core::u64, kMeshStreamCount> mOffsets{};

        core::float3 mSortCenter{};
        core::float3 mBoundsExtent{};

        core::u64 mTopologyHash{};
        core::u32 mVertexCount{};
        core::u32 mStoredVertexCount{};
        bool mSkinned{};
    };

    /** A mesh as the renderer keeps it: packed attributes, indices, meshlets and shadow versions. */
    class MeshRenderData final : public core::ReferenceCounted<MeshRenderData>, public core::RevisionTracked {
    public:
        /**
         * @param levels From the file, fine to coarse; without any they are made here.
         * @param morphs A mesh with morph targets draws only vertices that they can move, so it makes its levels itself.
         */
        MeshRenderData( eastl::span<const asset::VertexDescription_Std430Alignment> vertices,
                        eastl::span<const core::u32> indices, bool skinned, MeshKind kind = MeshKind::eSolid,
                        eastl::span<const MeshLevelSource> levels = {}, eastl::span<const MorphTarget> morphs = {} );
        /** Private runtime copy for deformable instances; imported mesh sources stay shared. */
        explicit MeshRenderData( const MeshRenderData& source );
        /** Restores data built earlier, without building meshlets or shadow levels again. */
        explicit MeshRenderData( MeshRenderDataParts&& parts );

        /** Publish local-space soft-body positions and rebuild area-weighted normals/bounds. */
        auto UpdatePositions( eastl::span<const core::float3> positions ) -> void;
        /** Gives a copy of @p source the shape its morph targets make. @param weights One for each target. */
        auto ShowMorphTargets( const MeshRenderData &source, eastl::span<const core::f32> weights ) -> void;
        /** Before anyone draws it. */
        auto SetLodSettings( const MeshLodSettings &settings ) -> void;
        auto SetVirtualMesh( core::Ref<VirtualMesh> mesh ) -> void;
        auto SetMorphTargets( eastl::shared_ptr<const MorphTargets> targets ) -> void;

        /** Widens the bounds, for a mesh that stands in for a larger one. Before anyone draws it. */
        auto EncloseBounds( const core::float3 &low, const core::float3 &high ) -> void;

        /** The mesh from one of its levels on, with only the vertices those draw. Bounds and clusters stay the full mesh's. */
        MKT_NODISCARD auto CreateFromLevel( core::usize level ) const -> core::RefConst<MeshRenderData>;

        MKT_NODISCARD auto GetMeshletStreams() const -> const MeshletStreams &;
        MKT_NODISCARD auto GetMeshletData() const -> eastl::span<const core::ubyte>;
        MKT_NODISCARD auto GetAttributes() const -> eastl::span<const core::ubyte>;
        /** The position stream of GetAttributes. */
        MKT_NODISCARD auto GetPositions() const -> eastl::span<const core::float3>;
        /** The attributes as one record per vertex, for the few passes that read whole vertices. */
        MKT_NODISCARD auto GetVertices() const -> eastl::vector<asset::VertexDescription_Std430Alignment>;
        MKT_NODISCARD auto GetIndices() const -> eastl::span<const core::u32>;
        /**
         * The indices of every level of detail, in the order of GetLods. They follow GetIndices
         * in the index arena, and triangles go on counting from there.
         */
        MKT_NODISCARD auto GetLodIndices() const -> eastl::span<const core::u32>;
        /**
         * The levels of detail from fine to coarse; empty for small, skinned and deformed meshes.
         * Level 0 is the full mesh with vertices that differ only in normal or texture joined:
         * passes that read nothing but positions draw it, the others draw GetIndices.
         */
        MKT_NODISCARD auto GetLods() const -> eastl::span<const MeshLod>;
        /** The mesh's own vertices; those that only coarser levels draw come after them. */
        MKT_NODISCARD auto GetVertexCount() const -> core::u32;
        /** How many vertices each stream of GetAttributes holds, with those of the levels. */
        MKT_NODISCARD auto GetStoredVertexCount() const -> core::u32;
        /** Immutable index ordering, computed once and shared by runtime deformation copies. */
        MKT_NODISCARD auto GetTopologyHash() const -> core::u64;
        MKT_NODISCARD auto GetOffsets() const -> const eastl::array<core::u64, kMeshStreamCount> &;
        MKT_NODISCARD auto GetSortCenter() const -> core::float3;
        MKT_NODISCARD auto GetBoundsExtent() const -> core::float3;
        MKT_NODISCARD auto IsSkinned() const -> bool;
        /** The same mesh as clusters, where the model asks for virtual geometry; else nothing. */
        MKT_NODISCARD auto GetVirtualMesh() const -> const core::Ref<VirtualMesh> &;
        /** Null for a mesh with one shape. */
        MKT_NODISCARD auto GetMorphTargets() const -> const MorphTargets *;
        /** Whether this is only a coarse version of what its clusters show ( asset::StandInSettings ). */
        MKT_NODISCARD auto IsStandIn() const -> bool;

        ~MeshRenderData() override = default;

    private:
        // [Internal usage]
        auto UpdateMeshletBounds( eastl::span<const core::float3> positions ) -> void;
        auto BuildMeshlets( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void;
        auto PackAttributes( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void;
        auto ReadVertex( core::usize index, asset::VertexDescription_Std430Alignment &vertex ) const -> void;

        // Levels of detail. What draws vertices of its own appends them.
        auto BuildFullLevel( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void;
        auto BuildSolidLods( eastl::span<const asset::VertexDescription_Std430Alignment> vertices ) -> void;
        auto BuildCardLods( eastl::vector<asset::VertexDescription_Std430Alignment> &vertices ) -> bool;
        auto AppendLevels( eastl::vector<asset::VertexDescription_Std430Alignment> &vertices, eastl::span<const MeshLevelSource> levels ) -> void;
        auto AppendLevel( eastl::span<const core::u32> indices, core::f32 error ) -> void;

    private:
        // Meshlets.
        MeshletStreams mMeshlets{};
        eastl::vector<core::ubyte> mMeshletData{};

        // Indices, and those of the levels of detail.
        eastl::vector<core::u32> mIndices{};
        eastl::vector<core::u32> mLodIndices{};
        eastl::vector<MeshLod> mLods{};

        // Vertex streams, and where each starts.
        eastl::vector<core::ubyte> mAttributes{};
        eastl::array<core::u64, kMeshStreamCount> mOffsets{};

        core::float3 mSortCenter{};
        core::float3 mBoundsExtent{};

        core::u64 mTopologyHash{};
        core::u32 mVertexCount{};
        core::u32 mStoredVertexCount{};
        bool mSkinned{};

        core::Ref<VirtualMesh> mVirtualMesh{};
        eastl::shared_ptr<const MorphTargets> mMorphTargets{};
    };
    using MeshRenderDataHandle = core::RefConst<MeshRenderData>;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_MESH_RENDER_DATA_HH
