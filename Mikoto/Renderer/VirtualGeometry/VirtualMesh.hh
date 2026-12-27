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


#ifndef MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_MESH_HH
#define MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_MESH_HH

#include <fstream>

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Core/VirtualGeometryTypes.hh>

namespace mikoto::renderer {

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
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_MESH_HH
