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

#ifndef MIKOTO_GRAPHICS_VIRTUAL_GEOMETRY_WORLD_HH
#define MIKOTO_GRAPHICS_VIRTUAL_GEOMETRY_WORLD_HH

#include <mutex>

#include <EASTL/optional.h>
#include <EASTL/priority_queue.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Modules/Geometry/VirtualMesh.hh>

#include <Rhi/AccelerationStructure.hh>
#include <Rhi/QueryPool.hh>

namespace mikoto::graphics {

    class GeometryArena;
    struct GeometrySceneInfo;
    class RayTracingContext;

    // =================================================
    // Ranges of a buffer
    // =================================================

    /** Hands out ranges of a table or buffer whose contents live elsewhere, in whatever unit the owner counts. */
    class RangeAllocator final {
    public:
        /** Forgets every range. */
        auto Reset( core::u32 capacity ) -> void;

        /** Adds room at the end. */
        auto Grow( core::u32 capacity ) -> void;

        auto Free( core::u32 first, core::u32 count ) -> void;

        /** The first range that is large enough. */
        MKT_NODISCARD auto Allocate( core::u32 count ) -> eastl::optional<core::u32>;

        /** As Allocate, with room added when there is none, up to @p limit. */
        MKT_NODISCARD auto AllocateGrowing( core::u32 count, core::u32 limit = ~core::u32{} ) -> eastl::optional<core::u32>;

        MKT_NODISCARD auto GetCapacity() const -> core::u32 { return mCapacity; }
        MKT_NODISCARD auto GetUsed() const -> core::u32 { return mUsed; }

    private:
        struct Range {
            core::u32 mFirst{};
            core::u32 mCount{};
        };

    private:
        eastl::vector<Range> mFree{}; /**< in order, never touching */
        core::u32 mCapacity{};
        core::u32 mUsed{};
    };

    // =================================================
    // The meshes of a world
    // =================================================

    /** Where the clusters of a world stand. */
    struct VirtualGeometryStatistics {
        core::u32 mMeshes{};
        core::u32 mClusters{}; /**< of all meshes and levels */

        core::u32 mGroups{};
        core::u32 mResidentGroups{};
        core::u32 mLoadingGroups{};

        core::usize mPoolBytes{};
        core::usize mUsedBytes{};
        core::usize mTotalBytes{}; /**< of every page of every mesh */

        core::f32 mErrorScale{ 1.0f }; /**< above 1 the picture asks for more than fits, so it gets less detail */
    };

    /** What a cluster in memory holds, for those that build something from it. */
    struct VirtualClusterCounts {
        core::u32 mFinerGroup{ kVirtualNoIndex }; /**< of its mesh, as VirtualCluster::mFinerGroup */
        core::u16 mVertices{};
        core::u16 mTriangles{};
    };

    /**
     * The virtual meshes of a world on the GPU: their tables, always whole, and a pool of pages. Views say which groups they
     * would draw ( Request ); missing ones are read on workers and appear some frames later, until then a simpler version
     * stands in. Groups nobody has asked for in a while make room for others.
     *
     * A group is only ever there together with all of its simpler versions, which the choice of clusters relies on
     * ( base/VirtualGeometry.slang ). The simplest of a mesh never leave.
     */
    class VirtualGeometryWorld final {
    public:
        VirtualGeometryWorld();

        /** Some view draws clusters this frame. Without any, nothing is loaded, and after a while all is given back. */
        auto KeepAlive() -> void;

        /** The groups that a view of a recent frame would draw, a bit each. */
        auto Request( eastl::span<const core::u32> groups ) -> void;

        /** Asks for all that a mesh needs to be off by no more than @p error, in its own space. */
        auto RequestDetail( core::u32 mesh, core::f32 error ) -> void;

        /** How much of the GPU Device's memory the pages may take. The most that any view of a frame allows counts. */
        auto SetMemoryShare( core::f32 share ) -> void;

        /** Follows the meshes of @p arena, takes what has been read and asks for more. Before the arena's own preparation. */
        auto Prepare( FGResourcePreparationContext &context, const GeometrySceneInfo &info, GeometryArena &arena ) -> void;
        auto Upload( TransferContext &context, const GeometrySceneInfo &info ) -> void;
        auto Clear() -> void;

        /** Changes with everything that a view would draw differently. */
        MKT_NODISCARD auto GetRevision() const -> core::u64;

        /** The most groups that any index in the tables may name. */
        MKT_NODISCARD auto GetGroupCapacity() const -> core::u32;
        MKT_NODISCARD auto HasMeshes() const -> bool;
        /** Of the deepest mesh ( VirtualMeshDescription ). */
        MKT_NODISCARD auto GetDepth() const -> core::u32;
        MKT_NODISCARD auto GetErrorScale() const -> core::f32;
        MKT_NODISCARD auto GetStatistics() const -> VirtualGeometryStatistics;

        // One mesh, by its place in the tables.
        MKT_NODISCARD auto GetMeshCount() const -> core::u32;
        /** Empty for a place without a mesh. */
        MKT_NODISCARD auto GetMesh( core::u32 mesh ) const -> const VirtualMeshHandle &;
        /** Changes when groups of the mesh come or go, or another mesh takes its place. Zero without a mesh. */
        MKT_NODISCARD auto GetMeshRevision( core::u32 mesh ) const -> core::u64;
        /** Tells the meshes apart that had the same place. */
        MKT_NODISCARD auto GetMeshSerial( core::u32 mesh ) const -> core::u64;
        /** The clusters of a group of the mesh; none while it isn't in memory. */
        MKT_NODISCARD auto GetClusters( core::u32 mesh, core::u32 group ) const -> eastl::span<const VirtualClusterCounts>;

    public:
        eastl::shared_ptr<FGSharedBufferStorage> mMeshStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mNodeStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mGroupStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mPageStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mPartStorage{ eastl::make_shared<FGSharedBufferStorage>() };

    private:
        // [Internal types]
        enum class GroupState : core::u8 {
            eAbsent,
            eLoading,
            eLoaded, /**< read, but a simpler version isn't there yet */
            eResident,
        };

        struct Group {
            core::u32 mMesh{};
            core::u32 mFirst{}; /**< its range of the pool, unless absent */
            core::u32 mCount{};
            core::u32 mUsers{}; /**< finer groups that aren't absent */
            core::u32 mPlace{}; /**< in mResident */
            core::u64 mLastWanted{};
            GroupState mState{};
            bool mIsPinned{};
            eastl::vector<VirtualClusterCounts> mClusters{}; /**< once it has been read */
        };

        struct Mesh {
            VirtualMeshHandle mSource{};
            core::u32 mArenaSlot{};
            core::u32 mFirstNode{};
            core::u32 mFirstGroup{};
            core::u32 mFirstPart{};
            core::u32 mMissingPins{};
            core::u64 mSerial{}; /**< tells late pages of an earlier mesh or pool apart */
            core::u64 mRevision{}; /**< GetMeshRevision */
            core::f32 mAllowedError{}; /**< RequestDetail, in the frame mLastDetail */
            core::u64 mLastDetail{};
        };

        /** A page as a worker hands it back; empty when it couldn't be read. */
        struct Arrival {
            core::u32 mMesh{};
            core::u32 mGroup{}; /**< of the world */
            core::u64 mSerial{};
            eastl::vector<core::ubyte> mBytes{};
        };

        /** Outlives the world while workers still read for it. */
        struct Inbox {
            std::mutex mMutex{};
            eastl::vector<Arrival> mArrivals{};
        };

    private:
        // [Internal usage]
        auto FollowMeshes( GeometryArena &arena ) -> void;
        auto AddMesh( const VirtualMeshHandle &source, core::u32 arenaSlot ) -> void;
        auto RemoveMesh( core::u32 mesh ) -> void;

        /** Another pool holds nothing: every mesh starts over. */
        auto ResizePool( FGResourcePreparationContext &context, const GeometrySceneInfo &info, GeometryArena &arena ) -> void;

        auto TakeArrivals( GeometryArena &arena ) -> void;
        auto Publish( core::u32 group, GeometryArena &arena ) -> void;
        auto Load() -> void;
        auto Release( core::u32 group ) -> void;

        /** @return False without room. */
        MKT_NODISCARD auto LoadGroup( core::u32 group ) -> bool;
        MKT_NODISCARD auto MakeRoom( core::u32 count ) -> eastl::optional<core::u32>;
        MKT_NODISCARD auto CanPublish( core::u32 group ) const -> bool;

        /** Whether a group can go: nobody asked for it lately, and nothing finer needs it. */
        MKT_NODISCARD auto IsUnused( const Group &group ) const -> bool;

        /** What those groups take that can't go. */
        MKT_NODISCARD auto CountUsed() const -> core::usize;

        /** How many times more a mesh is off without a group than some view allows; zero when none has said. */
        MKT_NODISCARD auto GetUrgency( core::u32 group ) const -> core::f32;
        auto Forget( Group &group ) -> void;

    private:
        eastl::vector<Mesh> mMeshes{};
        eastl::vector<core::u32> mFreeMeshes{};
        core::u64 mSerial{};
        core::u64 mArenaRevision{ ~core::u64{} };

        // The tables, as the GPU has them.
        eastl::vector<VirtualMeshRecord> mRecords{};
        eastl::vector<VirtualGroup> mGroupRows{};
        RangeAllocator mNodeRanges{};
        RangeAllocator mGroupRanges{};
        RangeAllocator mPartRanges{}; /**< rows for parts, and for whom identities belong to */

        // Pages.
        eastl::vector<Group> mGroups{}; /**< beside mGroupRows */
        eastl::vector<core::u32> mResident{}; /**< the groups in that state */
        RangeAllocator mPool{};         /**< in units of kVirtualPageAlignment */
        eastl::vector<core::u32> mRequests{};
        eastl::vector<core::u32> mLoads{};
        eastl::vector<core::u32> mLoaded{};
        eastl::vector<core::u32> mUnused{};/**< what may leave, the best last */
        bool mIsUnusedKnown{};
        core::usize mLoadingBytes{};
        eastl::shared_ptr<Inbox> mInbox{ eastl::make_shared<Inbox>() };

        // What the next upload has to do.
        eastl::vector<Arrival> mPages{};
        eastl::vector<core::u32> mDirtyMeshes{};
        eastl::vector<core::u32> mDirtyGroups{};

        // Settings and time.
        core::f32 mMemoryShare{};
        core::f32 mAllowedShare{}; /**< by the views since the last preparation */
        core::f32 mErrorScale{ 1.0f };
        core::usize mUsedPages{}; /**< CountUsed, while mErrorScale is above 1 */
        core::u64 mFrame{};
        core::u64 mLastUse{};
        core::u64 mLastShortage{};
        core::u64 mRevision{};
    };

    // =================================================
    // The same for rays
    // =================================================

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
     * Each cluster in memory is built once, into a place of just its size: the GPU Device says how large it gets, and a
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

        /** Sizes that the GPU Device was asked for. */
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

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_VIRTUAL_GEOMETRY_WORLD_HH
