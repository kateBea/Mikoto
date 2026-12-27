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


#ifndef MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_GEOMETRY_WORLD_HH
#define MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_GEOMETRY_WORLD_HH

#include <mutex>

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/VirtualGeometry/RangeAllocator.hh>
#include <Renderer/VirtualGeometry/VirtualMesh.hh>

namespace mikoto::renderer {

    class GeometryArena;
    struct GeometrySceneInfo;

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

        /** How much of the graphics card's memory the pages may take. The most that any view of a frame allows counts. */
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
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_VIRTUAL_GEOMETRY_VIRTUAL_GEOMETRY_WORLD_HH
