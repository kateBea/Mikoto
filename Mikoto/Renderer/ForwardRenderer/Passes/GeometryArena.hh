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

namespace mikoto::renderer {

    class TransferContext;
    struct GeometrySceneInfo;

    /** CPU view of one resident mesh. Offsets match its GeometryMeshRecord. */
    struct GeometryMeshAllocation {
        eastl::array<core::u32, kMeshStreamCount> mStreamOffsets{};// bytes into the attribute arena
        core::u32 mFirstIndex{};
        core::u32 mIndexCount{};
        core::u32 mShadowFirstIndex{};
        core::u32 mMeshletOffset{};// bytes into the meshlet arena
        core::u32 mSlot{ kGeometryInvalidIndex };
    };

    /** World-owned residency of mesh data in three shared arenas:
     *
     *   attributes   each mesh's packed MeshRenderData streams, starting 48-byte aligned
     *   indices      mesh-local u32 indices, then the mesh's shadow-LOD index stream
     *   meshlets     the mesh's meshlet blob (descriptions, vertex remap, triangles)
     *
     * plus the GPU mesh table (GeometryMeshRecord per slot) and the shadow-LOD table.
     * Slots are stable while a mesh stays resident; ranges move only when the arenas
     * repack, which bumps the layout revision.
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

        /** Records every pending upload: new meshes, refreshed streams, table rows. */
        auto Upload( TransferContext &context, const GeometrySceneInfo &info ) -> void;

        auto Clear() -> void;

        /** @return The mesh's slot, allocating its ranges on first use. */
        MKT_NODISCARD auto Acquire( const MeshRenderDataHandle &mesh ) -> core::u32;
        /** @return The resident allocation of @p mesh, or nullptr. */
        MKT_NODISCARD auto Find( const MeshRenderData *mesh ) const -> const GeometryMeshAllocation *;
        MKT_NODISCARD auto Get( core::u32 slot ) const -> const GeometryMeshAllocation &;
        MKT_NODISCARD auto GetRecord( core::u32 slot ) const -> const GeometryMeshRecord &;
        MKT_NODISCARD auto GetSource( core::u32 slot ) const -> const MeshRenderData *;
        MKT_NODISCARD auto GetSlotCount() const -> core::u32;

        /** Sizes the arenas and tables before recording. Repacks when slots were freed.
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
        eastl::shared_ptr<FGSharedBufferStorage> mShadowLodTable{ eastl::make_shared<FGSharedBufferStorage>() };

    private:
        // [Internal types]
        struct Entry {
            MeshRenderDataHandle mSource{};
            GeometryMeshAllocation mAllocation{};
            core::u64 mLastSeen{};
            core::u64 mUploadedRevision{ ~core::u64{} };
            bool mUploaded{};
        };

    private:
        // [Internal usage]
        auto Layout() -> void;
        auto Place( core::u32 slot ) -> void;
        auto WriteRecord( core::u32 slot ) -> void;

    private:
        eastl::vector<Entry> mEntries{};
        eastl::vector<GeometryMeshRecord> mRecords{};
        eastl::vector<GeometryShadowLod> mShadowLods{};

        eastl::vector<core::u32> mFreeSlots{};
        eastl::vector<core::u32> mDirtyRecords{};
        eastl::vector<core::u32> mRefreshed{};

        ankerl::unordered_dense::map<const MeshRenderData *, core::u32> mSlots{};

        // How much of each arena is in use.
        core::usize mAttributeBytes{};
        core::usize mIndexCount{};
        core::usize mMeshletBytes{};

        // What the next upload has to do.
        core::u64 mLayoutRevision{};
        bool mRepack{};
        bool mShadowLodsDirty{};
        bool mUploadAll{};
        bool mMeshletsResident{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_ARENA_HH
