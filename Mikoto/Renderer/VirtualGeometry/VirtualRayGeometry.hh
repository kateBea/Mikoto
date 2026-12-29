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


#ifndef MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_RAY_GEOMETRY_HH
#define MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_RAY_GEOMETRY_HH

#include <EASTL/priority_queue.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Rhi/AccelerationStructure.hh>
#include <Renderer/Rhi/QueryPool.hh>
#include <Renderer/VirtualGeometry/RangeAllocator.hh>
#include <Renderer/VirtualGeometry/VirtualGeometryWorld.hh>

namespace mikoto::renderer {

    class RayTracingContext;

    /** What rays have of a world's clusters. */
    struct VirtualRayStatistics {
        core::u32 mMeshes{};
        core::u32 mClusters{};
        core::usize mUsedBytes{};
        core::usize mCapacityBytes{};
    };

    /**
     * The clusters of a world's virtual meshes as rays meet them ( GpuFeatureSupportFlagsBits::ClusterStructures ).
     *
     * Each cluster in memory is built once, into a place of just its size: the graphics card says how large it gets, and a
     * few frames later the processor finds room for it. A mesh is then put together from the finest clusters it has, which
     * takes next to no time, whenever some come or go. All of its instances share that one structure.
     *
     * The simplest version of every mesh comes first, then finer ones, those before all others whose absence would show most
     * from where the mesh is seen ( WantDetail ). So a scene of thousands of meshes is complete within moments, and with too
     * little memory what is far away stays coarse, not what is near.
     * https://github.com/nvpro-samples/vk_lod_clusters/blob/main/docs/clas_allocation.md
     */
    class VirtualRayGeometry final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Ray tracing" };

        /** Whether this device can. */
        MKT_NODISCARD static auto IsSupported() -> bool;

        /** Rays of some view meet clusters this frame. After a while without any, all is given back. */
        auto KeepAlive() -> void;

        /** Some view is content with @p mesh being off by @p error, in its own space. The strictest view counts. */
        auto WantDetail( core::u32 mesh, core::f32 error ) -> void;

        /** The work of a frame, after the world's own uploads. */
        auto Register( FrameGraph &graph ) -> void;

        /** Follows the clusters in memory and plans the frame. After @p world has prepared itself. */
        auto Prepare( const VirtualGeometryWorld &world ) -> void;
        auto Clear() -> void;

        /** What an instance of the mesh is made of; empty while it can't be traced, or when another mesh has its place. */
        MKT_NODISCARD auto GetStructure( core::u32 mesh, core::u64 serial ) const -> rhi::AccelStructureHandle;

        /** Whether finer clusters keep arriving. */
        MKT_NODISCARD auto IsRefining() const -> bool;

        /** Changes with every structure. */
        MKT_NODISCARD auto GetRevision() const -> core::u64;

        /** Changes when a mesh can be traced that couldn't be, or the other way around. */
        MKT_NODISCARD auto GetMeshRevision() const -> core::u64;
        MKT_NODISCARD auto GetStatistics() const -> VirtualRayStatistics;

    private:
        // [Internal types]
        enum class GroupState : core::u8 {
            eAbsent,
            eWaiting, /**< for its turn */
            eAsked,   /**< how large its clusters get */
            eMeasured,
            eBuilt,
        };

        struct Group {
            GroupState mState{};
            /** Kept for when the group comes back: clusters never change. */
            eastl::vector<core::u32> mSizes{};
            eastl::vector<rhi::DeviceAddress> mAddresses{};
            core::u32 mUnits{}; /**< room that its clusters take, once they are measured */
            core::u32 mChunk{};
            core::u32 mFirst{}; /**< its range of the chunk, in units of the alignment */
            core::u32 mCount{};
            bool mIsNeeded{}; /**< its mesh can't be traced without it */
        };

        struct Mesh {
            VirtualMeshHandle mSource{};
            core::u64 mSerial{};   /**< VirtualGeometryWorld::GetMeshSerial */
            core::u64 mRevision{}; /**< VirtualGeometryWorld::GetMeshRevision, as last seen */
            eastl::vector<Group> mGroups{};
            eastl::vector<core::u32> mOrder{};   /**< its groups, the simplest first */
            eastl::vector<core::u32> mPresent{}; /**< of those, the ones in memory */
            core::f32 mAllowedError{};           /**< what it may be off by; zero until a view says so */
            core::f32 mWantedError{};            /**< the same, by the views since the last ranking */
            rhi::AccelStructureHandle mStructure{};
            bool mIsChanged{};
            bool mHasLost{}; /**< something its structure uses is gone */
        };

        struct GroupName {
            core::u32 mMesh{};
            core::u32 mGroup{};
            core::u64 mSerial{};
            core::u32 mCount{}; /**< of clusters, in a question */
            core::f32 mUrgency{}; /**< GetUrgency */

            MKT_NODISCARD auto operator<( const GroupName &other ) const -> bool {
                return mUrgency < other.mUrgency;
            }
        };

        /** Clusters lie in blocks, which come and go; an address in one never changes. */
        struct Chunk {
            rhi::BufferHandle mBuffer{};
            rhi::DeviceAddress mAddress{};
            RangeAllocator mRanges{};
            core::u32 mNeededGroups{};
        };

        /** Sizes that the graphics card was asked for. */
        struct Question {
            eastl::vector<GroupName> mGroups{};
            rhi::BufferHandle mSizes{};
            rhi::QueryPoolHandle mAnswered{}; /**< a timestamp behind the copy */
        };

        /** A cluster to unpack, as VirtualRayClusters_Comp.slang reads it. */
        struct Job {
            core::u32 mMesh{};
            core::u32 mGroup{};
            core::u32 mCluster{};
            core::u32 mPadding{};
        };

        struct Plan {
            eastl::vector<Job> mJobs{}; /**< those to build, then those to measure */
            eastl::vector<rhi::ClusterGeometry> mClusters{}; /**< beside mJobs, without the addresses of their corners */
            core::usize mBuildCount{};
            eastl::vector<GroupName> mAsked{};
            eastl::vector<rhi::AccelStructureHandle> mStructures{};
        };

    private:
        // [Internal usage]
        auto FollowMeshes( const VirtualGeometryWorld &world ) -> void;
        auto FollowGroups( const VirtualGeometryWorld &world, core::u32 mesh ) -> void;
        auto TakeAnswers() -> void;
        auto PlanBuilds( const VirtualGeometryWorld &world ) -> void;
        auto PlanMeshes( const VirtualGeometryWorld &world ) -> void;
        auto AddJobs( const VirtualGeometryWorld &world, const GroupName &name ) -> void;

        /** How many times more a mesh is off without a group than it may be; the most for one that it can't be traced without. */
        MKT_NODISCARD auto GetUrgency( const Mesh &mesh, core::u32 group ) const -> core::f32;

        /** Orders all groups by how urgent they are. Without room for all, the least urgent wait, or leave. */
        auto Rank() -> void;

        /** Puts a group in line, unless there is no room for something of so little urgency. */
        auto Await( const GroupName &name, GroupState state ) -> void;
        auto FreeGroup( Group &group ) -> void;
        auto FreeMesh( Mesh &mesh ) -> void;
        auto Build( RayTracingContext &context ) -> void;

        /** Puts a mesh together from the clusters it has. */
        auto PlanMesh( const VirtualGeometryWorld &world, core::u32 index ) -> void;

        /** @param isNeeded The mesh can't be traced without it. @return False without memory. */
        MKT_NODISCARD auto PlaceGroup( Group &group, bool isNeeded ) -> bool;
        MKT_NODISCARD auto AddChunk( core::u32 units, bool isNeeded ) -> bool;

        /** Leaves blocks to other users of the graphics memory ( MemoryShares ), where no mesh depends on them. */
        auto GiveBack() -> void;
        MKT_NODISCARD auto GetChunkBytes( const Chunk &chunk ) const -> core::usize;

    private:
        eastl::vector<Mesh> mMeshes{}; /**< beside those of the VirtualGeometryWorld */
        eastl::vector<Chunk> mChunks{};
        eastl::priority_queue<GroupName> mWaiting{};  /**< to be measured */
        eastl::priority_queue<GroupName> mMeasured{}; /**< to be built */
        eastl::vector<Question> mQuestions{};
        Plan mPlan{};

        // Graph resources.
        FGBufferHandle mJobBuffer{};
        FGBufferHandle mCornerBuffer{};
        FGPipelineHandle mPipeline{};

        core::u64 mFrame{};
        core::u64 mLastUse{};
        core::u64 mLastBuild{}; /**< of a cluster */
        core::u64 mRevision{};
        core::u64 mMeshRevision{};
        core::u32 mNextMesh{}; /**< whose turn it is to get finer */
        core::usize mRankedLimit{};  /**< the memory that the last ranking went by */
        core::f32 mLeastUrgency{};   /**< there is no room for less urgent groups */
        bool mIsRanked{};            /**< nothing has changed since */
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_RAY_GEOMETRY_HH
