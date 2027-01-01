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

#ifndef MIKOTO_GRAPHICS_VIRTUAL_MESH_HH
#define MIKOTO_GRAPHICS_VIRTUAL_MESH_HH

#include <fstream>

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Assets/Importer.hh>
#include <Assets/MeshGeometry.hh>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Graphics/Core/GeometryTypes.hh>

// Virtual geometry: a mesh as clusters of up to 128 triangles at every level of detail. What the GPU reads is
// mirrored in base/VirtualGeometry.slang.

// What a virtual mesh is made of before it is packed into pages ( VirtualMeshBuilder.cc ).

namespace mikoto::graphics {

    // =================================================
    // What files and shaders share
    // =================================================

    // Sizes. A visibility identity names a triangle by group, cluster and place, so these fill its 31 bits.
    inline constexpr core::u32 kVirtualTriangleBits{ 7 };
    inline constexpr core::u32 kVirtualClusterBits{ 5 };
    inline constexpr core::u32 kVirtualGroupBits{ 31 - kVirtualTriangleBits - kVirtualClusterBits };
    inline constexpr core::u32 kVirtualMaxTriangles{ 1u << kVirtualTriangleBits };
    inline constexpr core::u32 kVirtualMaxVertices{ 128 };
    inline constexpr core::u32 kVirtualMaxClusters{ 1u << kVirtualClusterBits }; /**< in a group */
    inline constexpr core::u32 kVirtualMaxGroups{ 1u << kVirtualGroupBits };     /**< in a mesh */
    inline constexpr core::u32 kVirtualMaxWorldGroups{ 1u << 22 };               /**< in a world, enough for five billion triangles: views tell which they want with a bit each */
    inline constexpr core::u32 kVirtualNodeWidth{ 16 };                          /**< children of a node */

    /** Pages lie at multiples of this in a mesh and in the pool. */
    inline constexpr core::u32 kVirtualPageAlignment{ 16 };
    inline constexpr core::u32 kVirtualNoIndex{ ~core::u32{} };

    /** In a triangle's identity: it names one of a cluster, not of the mesh's index buffer. */
    inline constexpr core::u32 kVirtualTriangleFlag{ 1u << 31 };

    /** The identity of a cluster's first triangle; the others count up from it. */
    MKT_NODISCARD constexpr auto GetVirtualTriangle( const core::u32 group, const core::u32 cluster ) -> core::u32 {
        return kVirtualTriangleFlag | ( ( ( group << kVirtualClusterBits ) | cluster ) << kVirtualTriangleBits );
    }

    // VirtualMeshRecord::mFlags: what a vertex has besides position and normal.
    inline constexpr core::u32 kVirtualUv1Bit{ 1u << 0 };
    inline constexpr core::u32 kVirtualColorBit{ 1u << 1 };
    inline constexpr core::u32 kVirtualUv0Bit{ 1u << 2 };

    /**
     * Clusters that get simpler together. mError is what their simpler version is off by, so they are drawn where
     * that would be too much; its sphere encloses the spheres of every finer group it was made from.
     */
    struct alignas( 16 ) VirtualGroup {
        core::float3 mCenter{};
        core::f32 mRadius{};

        core::f32 mError{};
        core::u32 mClusterCount{};
        core::u32 mPage{ kVirtualNoIndex }; /**< where its clusters lie, in units of kVirtualPageAlignment; kVirtualNoIndex: not in memory */
        core::u32 mLevel{};
    };

    /**
     * A node of the tree over a level's groups, with the largest sphere and error below it. In a mesh with parts, one more
     * tree stands over those: a node without children and without a group names the part mFirstChild.
     */
    struct alignas( 16 ) VirtualNode {
        core::float3 mCenter{};
        core::f32 mRadius{};

        core::f32 mError{};
        core::u32 mFirstChild{};
        core::u32 mChildCount{};
        core::u32 mGroup{ kVirtualNoIndex }; /**< a leaf's */
    };

    /**
     * A part of a mesh made of building blocks: a block, and where it stands. Blocks have groups, nodes and pages in the
     * tables of the mesh like its own, but once for all of their parts, and in a space of their own.
     *
     * The groups of a mesh that a triangle's identity can name are those of every part, one part after the other, and then
     * the mesh's own. So parts share what is stored but not what they are called.
     */
    struct alignas( 16 ) VirtualPart {
        core::float4 mRows[3]{}; /**< from the block's space to the mesh's */

        core::u32 mFirstIdentity{}; /**< what its first group is called */
        core::u32 mFirstGroup{};    /**< of its block, in the mesh's table */
        core::u32 mFirstNode{};     /**< of its block; the roots come first */
        core::u32 mRootCount{};
    };

    // VirtualCluster::mLayout: what the material cuts out doesn't count here, since the triangles leave it out already.
    inline constexpr core::u32 kVirtualSolidBit{ 1u << 31 };

    /**
     * A cluster at the start of its group's page. Its vertices follow in the page: normals, texture coordinates and
     * colors of each, then the positions as a stream of bits, then three bytes per triangle.
     */
    struct alignas( 16 ) VirtualCluster {
        core::float3 mCenter{};
        core::u32 mFinerGroup{ kVirtualNoIndex }; /**< what this is the simpler version of; none for the full mesh. A block counts from its own first group */

        core::float3 mExtent{};
        core::u32 mCone{}; /**< axis and cutoff of its normals, 8 bits each */

        core::uint2 mOrigin{};   /**< three numbers of 21 bits on the mesh's grid */
        core::u32 mLayout{};     /**< vertices 8, triangles 8, bits of x, y and z 5 each, kVirtualSolidBit */
        core::u32 mVertices{};   /**< bytes from the page's start */

        core::float4 mUv0{}; /**< smallest, then size */
        core::float4 mUv1{};
    };

    /** A virtual mesh in the world's tables. */
    struct alignas( 16 ) VirtualMeshRecord {
        core::float3 mGridOrigin{};
        core::f32 mGridStep{};

        core::u32 mFirstNode{};
        core::u32 mRootCount{}; /**< nodes 0 to here: a tree per level, and one over the parts */
        core::u32 mFirstGroup{};
        core::u32 mFlags{};

        core::u32 mFirstPart{};      /**< in the table of parts */
        core::u32 mFirstOwner{};     /**< behind them, in rows of the same size: the part of each identity below mPartIdentities */
        core::u32 mPartIdentities{}; /**< from here on, identities name the mesh's own groups */
        core::u32 mBlockGroups{};    /**< rows before the mesh's own */
    };

    // =================================================
    // Clusters while they are made
    // =================================================

    /** A vertex as clusters keep it. */
    struct ClusterVertex {
        core::float3 mPosition{};
        core::float3 mNormal{};
        core::float2 mUv0{};
        core::float2 mUv1{};
        core::float4 mColor{ 1.0f };
    };

    struct ClusterDraft {
        eastl::vector<ClusterVertex> mVertices{};
        eastl::vector<core::ubyte> mTriangles{}; /**< three corners each */
        core::u32 mFinerGroup{ kVirtualNoIndex };
        core::u32 mCone{};
        bool mIsSolid{}; /**< kVirtualSolidBit */
    };

    struct GroupDraft {
        VirtualGroup mRecord{};
        eastl::vector<ClusterDraft> mClusters{};
    };

    /** The smallest sphere around spheres, each a center and a radius. */
    MKT_NODISCARD auto MergeSpheres( eastl::span<const core::float4> spheres ) -> core::float4;

    // =================================================
    // A mesh of clusters
    // =================================================

    /** Meshes with fewer triangles stay ordinary: their levels of detail are cheap enough. */
    inline constexpr core::usize kVirtualFewestTriangles{ 2'048 };

    /** What a virtual mesh is, without its pages. */
    struct VirtualMeshDescription {
        core::float3 mGridOrigin{}; /**< positions lie on this grid, so clusters that meet share their corners */
        core::f32 mGridStep{};

        core::u32 mRootCount{}; /**< of its trees */
        core::u32 mDepth{};     /**< levels of nodes from a root to the lowest group, through parts */
        core::u32 mFlags{};     /**< kVirtual*Bit */

        // With building blocks ( VirtualPart ).
        core::u32 mPartIdentities{}; /**< names of groups that belong to parts */
        core::u32 mBlockGroups{};    /**< groups before the mesh's own */

        // For statistics.
        core::u32 mLevelCount{};
        core::u32 mTriangleCount{}; /**< of the full mesh */
        core::u32 mClusterCount{};  /**< of all levels */
        core::u32 mVoxelCount{};    /**< triangles that stand for a voxel */
    };

    /** Which simpler groups each group went into: those with clusters made from it. */
    struct VirtualMeshLinks {
        eastl::vector<core::u32> mFirst{}; /**< per group, where its own start in mCoarser, plus the end */
        eastl::vector<core::u32> mCoarser{};
    };

    /** What of a virtual mesh is always in memory. */
    struct VirtualMeshTables {
        eastl::vector<VirtualGroup> mGroups{}; /**< of the blocks, then of the mesh */
        eastl::vector<VirtualNode> mNodes{};   /**< of the mesh, then of the blocks */
        VirtualMeshLinks mLinks{};

        eastl::vector<VirtualPart> mParts{};
        eastl::vector<core::u32> mOwners{}; /**< per identity of a part's group, the part */
    };

    /** Where a virtual mesh's pages lie on disk. */
    struct VirtualMeshSource {
        filesystem::Path mFile{};
        core::u64 mStamp{};  /**< the file's first bytes: another cook may have replaced it since */
        core::u64 mOffset{}; /**< of the first page */
        core::u64 mBytes{};  /**< of all pages */
    };

    /**
     * A mesh as clusters at every level of detail, for meshes too dense to draw or keep whole. The tables are always in
     * memory; the clusters themselves, a page per group, stay in the cooked file and are read when needed.
     */
    class VirtualMesh final : public core::ReferenceCounted<VirtualMesh> {
    public:
        /** @param pages Every group's clusters; VirtualGroup::mPage says where each starts. */
        VirtualMesh( const VirtualMeshDescription &description, VirtualMeshTables tables, eastl::vector<core::ubyte> pages );

        /** From a cook. */
        VirtualMesh( const VirtualMeshDescription &description, VirtualMeshTables tables, const VirtualMeshSource &source );

        /** The pages lie in a file now and leave memory. Before anyone reads them. */
        auto MoveToFile( const VirtualMeshSource &source ) -> void;

        MKT_NODISCARD auto GetDescription() const -> const VirtualMeshDescription & { return mDescription; }
        MKT_NODISCARD auto GetTables() const -> const VirtualMeshTables & { return mTables; }
        MKT_NODISCARD auto GetGroups() const -> eastl::span<const VirtualGroup> { return mTables.mGroups; }
        MKT_NODISCARD auto GetNodes() const -> eastl::span<const VirtualNode> { return mTables.mNodes; }

        /** Whether it is made of building blocks, so that its groups aren't all in its own space. */
        MKT_NODISCARD auto HasParts() const -> bool { return !mTables.mParts.empty(); }

        /** The groups that stand in for @p group where it is too fine or not in memory; none for the simplest. */
        MKT_NODISCARD auto GetCoarser( core::u32 group ) const -> eastl::span<const core::u32>;

        /** Only while they are in memory ( before MoveToFile ). */
        MKT_NODISCARD auto GetPages() const -> eastl::span<const core::ubyte> { return mPages; }
        MKT_NODISCARD auto GetSource() const -> const VirtualMeshSource & { return mSource; }
        MKT_NODISCARD auto GetPageBytes( core::u32 group ) const -> core::u32;

        ~VirtualMesh() override = default;

    private:
        VirtualMeshDescription mDescription{};
        VirtualMeshTables mTables{};

        // The pages: in memory, or in a file.
        eastl::vector<core::ubyte> mPages{};
        VirtualMeshSource mSource{};
    };
    using VirtualMeshHandle = core::RefConst<VirtualMesh>;

    /**
     * Reads pages, one after the other. The meshes of a model share their file, so it stays open from one to the next: use
     * one for all that is read at once, and let go of it, since the file can't be replaced meanwhile.
     */
    class VirtualPageReader final {
    public:
        /** Copies the page of @p group. @return False when the file can't be read, or belongs to another cook by now. */
        MKT_NODISCARD auto Read( const VirtualMesh &mesh, core::u32 group, eastl::span<core::ubyte> target ) -> bool;

    private:
        filesystem::Path mPath{};
        std::ifstream mFile{};
        core::u64 mStamp{};
    };

    // =================================================
    // Making one
    // =================================================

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

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_VIRTUAL_MESH_HH
