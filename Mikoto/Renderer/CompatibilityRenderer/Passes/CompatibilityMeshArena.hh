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
#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_MESH_ARENA_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_MESH_ARENA_HH

#include <ankerl/unordered_dense.h>
#include <EASTL/array.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Core/MeshRenderData.hh>

namespace mikoto::renderer {
    class FrameGraph;
    class RasterContext;
    class TransferContext;
    struct CompatibilityTargets;

    /** Where one mesh lives in the arena: its packed MeshRenderData attributes and indices. */
    struct CompatibilityMeshRange {
        core::usize mAttributeOffset{}; /**< Bytes; each stream starts at this plus MeshRenderData::GetOffsets(). */
        core::u32 mFirstIndex{};
        core::u32 mIndexCount{};
        core::u32 mFirstLodIndex{}; /**< Those of the levels of detail ( MeshRenderData::GetLods() ). */
        core::u32 mLodIndexCount{};
    };

    /** The meshes the compatibility renderer draws, in two graph-owned buffers bound as
     * conventional vertex streams and an index buffer. Meshes are uploaded from their
     * CPU MeshRenderData when first drawn or changed, and dropped after going unused.
     */
    class CompatibilityMeshArena {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Geometry" };

        static constexpr eastl::string_view kUploadPass{ "Compatibility.MeshUpload" };

        /** The streams the compatibility vertex shader reads, in MeshStream order; a skin adds its joints and weights. */
        static constexpr core::u32 kStreamCount{ static_cast<core::u32>( MeshStream::Joints0 ) };
        static constexpr core::u32 kSkinnedStreamCount{ static_cast<core::u32>( MeshStream::Count ) };

        /** Element sizes of those streams as MeshRenderData packs them ( float3 streams are 12 bytes ). */
        static constexpr eastl::array<core::u32, kSkinnedStreamCount> kStreamStrides{ 12, 12, 16, 8, 8, 16, 16, 16, 16 };

        /** Creates the arena buffers and the upload pass. A new graph starts empty. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

        /** Marks the mesh drawn this frame; Find returns its range once Prepare has run. */
        auto Acquire( const MeshRenderDataHandle &mesh ) -> void;

        /** Evicts unused meshes, places new ones, sizes the buffers and schedules the uploads. */
        auto Prepare( FrameGraph &graph ) -> void;

        /** Binds the arena's index buffer ( once per pipeline ). */
        auto BindIndices( RasterContext &context ) const -> void;

        /** Binds the mesh's streams to the vertex slots of its MeshStream.
         * @param skinned also binds the joints and weights, which only skinned meshes have.
         */
        auto BindStreams( RasterContext &context, const MeshRenderData &mesh, const CompatibilityMeshRange &range, bool skinned ) const -> void;

        MKT_NODISCARD auto Find( const MeshRenderData *mesh ) const -> const CompatibilityMeshRange *;

        MKT_NODISCARD auto GetIndices() const -> FGBufferHandle { return mIndices; }
        MKT_NODISCARD auto GetAttributes() const -> FGBufferHandle { return mAttributes; }

    private:
        // [Internal types]
        struct Entry {
            MeshRenderDataHandle mSource{};
            CompatibilityMeshRange mRange{};
            core::u64 mLastFrame{};
            core::u64 mUploadedRevision{};
            bool mPlaced{};
            bool mUploaded{};
        };

    private:
        // [Internal usage]
        auto Repack() -> void;
        auto Place( Entry &entry ) -> void;
        auto Upload( TransferContext &context ) -> void;

    private:
        ankerl::unordered_dense::map<const MeshRenderData *, Entry> mEntries{};
        eastl::vector<const MeshRenderData *> mPending{};// Uploads this frame.

        core::usize mAttributeEnd{};
        core::usize mIndexEnd{};
        core::usize mLiveAttributeBytes{};
        core::usize mLiveIndices{};
        core::u64 mFrame{};

        FGBufferHandle mAttributes{};
        FGBufferHandle mIndices{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_MESH_ARENA_HH
