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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_MESH_DRAWS_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_MESH_DRAWS_HH

#include <span>

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/vector.h>

#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::renderer {

    class GeometryCullModule;
    struct GeometryCullModuleInfo;
    struct DrawIndexedIndirectCommand;

    enum class MeshletCullingMode : core::u32 {
        eDisabled,
        eCompute,
        eTask,
    };

    enum class GeometryMeshCullView {
        eCameraFrustum,
        eCameraDepth,
        eLight, // Filtered lists retain CPU light/face/cascade command boundaries.
        eUnculledLight, // Shared original commands; mesh workgroups test each light.
    };

    struct GeometryMeshCullFrame {
        eastl::array<core::float4, 6> mPlanes{};
        core::u64 mOcclusionFrame{};
        core::u32 mFrustumEnabled{};
        core::u32 mPadding{};
    };

    constexpr core::u32 kGeometryMeshOrderedBit{ 1u };
    constexpr core::u32 kGeometryMeshLightCullBit{ 2u };
    // Consecutive single-instance commands share geometry, while each retains
    // its GPU-written visibility and packed firstInstance identity.
    constexpr core::u32 kGeometryMeshMultiDrawBit{ 4u };
    constexpr core::u32 kGeometryMeshDispatchLimit{ 65'535 };
    constexpr core::u32 kGeometryMeshOrderedTriangles{ 21 };
    constexpr core::u32 kGeometryMeshArgumentGroupSize{ 64 };

    // Structured-buffer ABI shared with GeometryMesh_Helpers.slang. The first
    // three words are the native Vulkan/D3D12 mesh-dispatch indirect arguments.
    struct GeometryMeshDrawRecord {
        core::u32 mGroupsX{};
        core::u32 mGroupsY{ 1 };
        core::u32 mGroupsZ{ 1 };
        core::u32 mDrawIndex{};
        core::u64 mFirstJob{};
        core::u32 mJobsPerInstance{};
        core::u32 mJobCapacity{};
        core::u32 mTriangleStride{};
        core::u32 mCullingMode{};
        core::u64 mGeometry{};
        core::u64 mIndices{};
        core::u64 mMeshlets{};
        core::u64 mMeshletVertices{};
        core::u64 mMeshletTriangles{};
        core::u64 mDrawCommands{};
        core::u64 mCullFrame{};
        core::u64 mVisibleJobs{};
        core::u32 mCullGroupOffset{};
        core::u32 mCullGroupCount{};
        core::u32 mDirectGroupsX{};
        core::u32 mDirectGroupsY{ 1 };
        core::u32 mDirectGroupsZ{ 1 };
        core::u32 mFlags{};
    };

    static_assert( sizeof( GeometryMeshDrawRecord ) == 128 );
    static_assert( offsetof( GeometryMeshDrawRecord, mGeometry ) == 40 );
    static_assert( offsetof( GeometryMeshDrawRecord, mDirectGroupsX ) == 112 );

    constexpr core::u32 kGeometryMeshDirectArgumentsOffset{ offsetof( GeometryMeshDrawRecord, mDirectGroupsX ) };
    constexpr core::u32 kGeometryMeshCullGroupSize{ 64 };
    constexpr core::usize kGeometryMeshVisibleBudget{ 64 * 1024 * 1024 };

    struct GeometryMeshCullGroup {
        core::u32 mRecord{};
        core::u32 mFirstJob{};
        core::u32 mMaskLow{};
        core::u32 mMaskHigh{};
        core::u32 mCount{};
        core::u32 mPrefix{};
    };

    struct GeometryMeshDrawStream {
        FGBufferHandle mBuffer{};
        FGBufferHandle mCullFrame{};
        FGBufferHandle mCullGroups{};
        FGBufferHandle mVisibleJobs{};
        MeshletCullingMode mCullingMode{ MeshletCullingMode::eDisabled };
        core::u32 mCullGroupCount{};
        bool mPrepared{};
        core::u64 mPreparedRevision{};
        core::u64 mPreparedSettingsRevision{};
        core::usize mPreparedCommandCount{};
        MeshletCullingMode mPreparedMode{ MeshletCullingMode::eDisabled };
        eastl::array<core::u64, 5> mPreparedAddresses{};
        eastl::vector<GeometryMeshDrawRecord> mRecords{};
        eastl::vector<GeometryMeshDrawRecord> mPreviousRecords{};
        eastl::vector<GeometryMeshCullGroup> mGroups{};
    };

    using GeometryMeshStreamGetter = eastl::function<GeometryMeshDrawStream &( core::Blackboard & )>;
    using GeometryMeshCommandGetter = eastl::function<std::span<const DrawIndexedIndirectCommand>()>;

    // Upload draw-level metadata after geometry/command preparation, then derive
    // dispatch counts from the GPU's instanceCount without visibility readback.
    auto RegisterGeometryMeshDraws( FrameGraph &graph, core::cstr name,
        GeometryCullModule &geometry, GeometryMeshDrawStream &stream, FGBufferHandle commands,
        GeometryMeshStreamGetter getStream, GeometryMeshCommandGetter getCommands,
        GeometryMeshCullView cullView = GeometryMeshCullView::eCameraDepth ) -> void;

    // Declare the complete shader-address indirection, including original indices
    // used by the non-meshlet fallback, and stable visible-job lists.
    auto UseGeometryMeshDraws( FGNodeBuilder &builder, const GeometryCullModuleInfo &geometry,
        const GeometryMeshDrawStream &stream, FGBufferHandle commands, bool direct = false ) -> void;

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_MESH_DRAWS_HH
