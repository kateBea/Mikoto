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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_ARENA_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_ARENA_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/GeometryTypes.hh>
#include <Renderer/Core/MeshRenderData.hh>
#include <Renderer/VirtualGeometry/RangeAllocator.hh>

namespace mikoto::renderer {

    class TransferContext;
    struct GeometrySceneInfo;

    /** CPU view of one resident mesh. Offsets match its GeometryMeshRecord. */
    struct GeometryMeshAllocation {
        eastl::array<core::u32, kMeshStreamCount> mStreamOffsets{}; /**< bytes into the attribute arena */
        core::u32 mFirstIndex{};
        core::u32 mIndexCount{};
        core::u32 mFirstLodIndex{};
        core::u32 mMeshletOffset{}; /**< bytes into the meshlet arena */
        core::u32 mMorphOffset{};   /**< bytes into the attribute arena; 0 without morph targets */
        core::u32 mSlot{ kGeometryInvalidIndex };
    };

    /** What the meshes of an arena take. */
    struct GeometryArenaMemory {
        core::usize mUsedBytes{};
        core::usize mFullBytes{}; /**< if each were there from its full level on */
    };

    /** World-owned residency of mesh data in three shared arenas:
     *
     *   attributes   each mesh's packed MeshRenderData streams, starting 48-byte aligned, and its MorphTargets
     *   indices      mesh-local u32 indices, then those of its levels of detail
     *   meshlets     the mesh's meshlet blob (descriptions, vertex remap, triangles)
     *
     * plus the GPU mesh table (GeometryMeshRecord per slot) and the table of levels of detail.
     * Slots are stable while a mesh stays resident; ranges move only when the arenas repack
     * or a mesh is exchanged for a version from another level on, which bumps the layout revision.
     */
    class GeometryArena {
    public:
        GeometryArena();

        /** Marks a mesh used at @p revision; meshes unused for a while are evicted. */
        auto Touch( core::u32 slot, core::u64 revision ) -> void;
        auto CollectUnused( core::u64 revision ) -> void;

        /** Re-uploads a mesh whose CPU streams changed (cloth, soft bodies). */
        auto Refresh( core::u32 slot ) -> void;
        auto RequestRepack() -> void;

        /** Views may draw the mesh as clusters: @p virtualMesh is its place among them + 1, or 0. */
        auto SetVirtualMesh( core::u32 slot, core::u32 virtualMesh ) -> void;

        /** Holds a mesh from level @p level on from now, as @p version, which MeshRenderData::CreateFromLevel made. */
        auto UseVersion( core::u32 slot, core::u32 level, const MeshRenderDataHandle &version ) -> void;
        /** @return True when it wasn't the full mesh. */
        auto UseFullMesh( core::u32 slot ) -> bool;

        /** Records every pending upload: new meshes, refreshed streams, table rows. */
        auto Upload( TransferContext &context, const GeometrySceneInfo &info ) -> void;

        auto Clear() -> void;

        /** The mesh's slot, allocating its ranges on first use. */
        MKT_NODISCARD auto Acquire( const MeshRenderDataHandle &mesh ) -> core::u32;
        /** The resident allocation of @p mesh, given as a whole or as the version held, or nullptr. */
        MKT_NODISCARD auto Find( const MeshRenderData *mesh ) const -> const GeometryMeshAllocation *;
        MKT_NODISCARD auto Get( core::u32 slot ) const -> const GeometryMeshAllocation &;
        MKT_NODISCARD auto GetRecord( core::u32 slot ) const -> const GeometryMeshRecord &;
        /** The version of the mesh whose data the arenas hold. */
        MKT_NODISCARD auto GetSource( core::u32 slot ) const -> const MeshRenderDataHandle &;
        MKT_NODISCARD auto GetFullMesh( core::u32 slot ) const -> const MeshRenderDataHandle &;
        MKT_NODISCARD auto GetFirstLevel( core::u32 slot ) const -> core::u32;
        MKT_NODISCARD auto GetVirtualMesh( core::u32 slot ) const -> core::u32;
        MKT_NODISCARD auto GetSlotCount() const -> core::u32;
        MKT_NODISCARD auto GetMemory() const -> GeometryArenaMemory;

        /** Sizes the arenas and tables before recording. Repacks when most of an arena is unused.
         * @return True when any live range moved (consumers re-read offsets).
         */
        MKT_NODISCARD auto Prepare( FGResourcePreparationContext &context, const GeometrySceneInfo &info ) -> bool;
        MKT_NODISCARD auto IsUploadPending() const -> bool;

        /** Changes whenever a mesh is added or a live range moves. */
        MKT_NODISCARD auto GetLayoutRevision() const -> core::u64;

    public:
        eastl::shared_ptr<FGSharedBufferStorage> mAttributes{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mIndices{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mMeshlets{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mMeshTable{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mLodTable{ eastl::make_shared<FGSharedBufferStorage>() };

    private:
        // [Internal types]
        struct Range {
            core::u32 mFirst{};
            core::u32 mCount{};
        };

        struct Entry {
            MeshRenderDataHandle mSource{}; /**< what the ranges hold: the full mesh, or it from a level on */
            MeshRenderDataHandle mFullMesh{};
            core::u32 mFirstLevel{};

            GeometryMeshAllocation mAllocation{};
            Range mAttributes{};
            Range mIndices{};
            Range mMeshlets{};

            core::u64 mLastSeen{};
            core::u64 mUploadedRevision{ ~core::u64{} };
            core::u32 mVirtualMesh{};
            bool mUploaded{};
        };

    private:
        // [Internal usage]
        auto Layout() -> void;
        auto Place( core::u32 slot ) -> void;
        auto Release( core::u32 slot ) -> void;
        auto WriteRecord( core::u32 slot ) -> void;

    private:
        eastl::vector<Entry> mEntries{};
        eastl::vector<GeometryMeshRecord> mRecords{};
        eastl::vector<GeometryLod> mLods{};

        eastl::vector<core::u32> mFreeSlots{};
        eastl::vector<core::u32> mDirtyRecords{};
        eastl::vector<core::u32> mRefreshed{};

        ankerl::unordered_dense::map<const MeshRenderData *, core::u32> mSlots{};

        // Each arena's ranges, in units of its alignment.
        RangeAllocator mAttributeRanges{};
        RangeAllocator mIndexRanges{};
        RangeAllocator mMeshletRanges{};

        // What the next upload has to do.
        core::u64 mLayoutRevision{};
        bool mRepack{};
        bool mLodsDirty{};
        bool mUploadAll{};
        bool mMeshletsResident{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_ARENA_HH
