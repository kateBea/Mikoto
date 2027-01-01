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

#ifndef MIKOTO_FRAME_GRAPH_FG_RESOURCES_HH
#define MIKOTO_FRAME_GRAPH_FG_RESOURCES_HH

#include <mutex>

#include <ankerl/unordered_dense.h>

#include <EASTL/atomic.h>
#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Resource.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/FGDescriptions.hh>
#include <FrameGraph/FGTypes.hh>
#include <FrameGraph/RayScenePartitions.hh>

#include <Memory/BufferSpan.hh>

#include <Rhi/Buffer.hh>
#include <Rhi/GpuDevice.hh>
#include <Rhi/GpuMemory.hh>
#include <Rhi/Texture.hh>

namespace mikoto::graphics {

    // =================================================
    // What a resource is, and the state it is in
    // =================================================

    /**
     * The state a resource was left in, or the one that a pass needs it in. Graph-owned history survives command buffers; it
     * advances only when the corresponding barrier is recorded, never during pass registration.
     */
    struct FGBarrierHistory {
        rhi::ResourceUsage mUsage{};
        bool mIsValid{};

        /** The scope is a run of concurrent writes ( FGResourceAccess::eWriteConcurrent ). */
        bool mConcurrentWrite{};

        /** The state after a barrier to @p usage: reads, and writes of one run, add to those before them. */
        MKT_NODISCARD auto Next( const rhi::ResourceUsage &usage, bool concurrentWrite = false ) const -> FGBarrierHistory;
    };

    /** Synchronization scope of one declared use: its layout, stages and accesses. */
    MKT_NODISCARD auto GetUseScope( FGResourceType type, const FGResourceTrack &usage ) -> FGBarrierHistory;

    /** Whether two uses of one resource can stand behind the same barrier: both only read, or both
     * write concurrently ( FGResourceAccess::eWriteConcurrent ), in the same layout. */
    MKT_NODISCARD auto AreSharedReads( const FGBarrierHistory &first, const FGBarrierHistory &second ) -> bool;

    /** Retained local-shape BLAS metadata, independent of any camera. A built structure
     * owns its geometry, so the revision identifies it even after its inputs move.
     */
    struct FGCachedBottomLevel {
        // What it was built from.
        core::u64 mRevision{};
        core::u64 mShape{};
        rhi::BufferHandle mVertices{};
        rhi::BufferHandle mIndices{};
        core::u32 mFirstIndex{};
        core::u32 mIndexCount{};
        core::u32 mVertexOffset{};
        core::u32 mVertexCount{};
        core::u32 mVertexStride{};
        rhi::OpacityMicromapHandle mOpacityMicromap{};

        core::u32 mRefits{}; /**< since it was last built */
        rhi::AccelStructureHandle mStructure{};

        /** Whether it holds this very shape. */
        MKT_NODISCARD auto CanReuse( const FGAccelerationGeometry &geometry ) const -> bool;
        /** Whether it can be built again for this shape's new vertices. */
        MKT_NODISCARD auto CanUpdate( const FGAccelerationGeometry &geometry, const rhi::BufferHandle &vertices, const rhi::BufferHandle &indices ) const -> bool;
    };

    /** Bottom levels whose small sizes were asked for; the GPU Device answers a few frames later. */
    struct FGPendingCompaction {
        rhi::QueryPoolHandle mSizes{};
        eastl::vector<rhi::AccelStructureHandle> mStructures{};
    };

    /** World-owned acceleration data; graph handles/descriptors remain local. */
    struct FGSharedAccelerationStorage {
        rhi::AccelStructureHandle mStructure{};
        eastl::vector<FGCachedBottomLevel> mBottomLevels{};
        eastl::vector<FGPendingCompaction> mCompactions{};
        RayScenePartitions mPartitions{}; /**< the scene itself, while it is built in partitions */

        /** Whether some bottom levels can be made smaller now: worth another build. */
        MKT_NODISCARD auto HasCompactedSizes() const -> bool;
    };

    /** Backing allocation and recorded access scopes shared by sequential view graphs.
     * All readers/writers use the graphics queue; concurrent queue ownership requires
     * an explicit submission dependency before using this binding.
     */
    struct FGSharedBufferStorage {
        /** Creation metadata follows the world-owned allocation, not any view graph. */
        rhi::BufferCreateDescription mDescription{};
        rhi::BufferHandle mBuffer{};
        FGBarrierHistory mBarrierHistory{};
        /** Nobody ever writes it: every queue may read it, not only the graphics one. */
        bool mIsUnused{};
    };

    /** A texture several graphs use, and where the last of them left it. */
    struct FGSharedTextureStorage {
        rhi::TextureHandle mTexture{};
        FGBarrierHistory mBarrierHistory{};
    };

    /** A texture that a frame brings into the graph. */
    struct FGFrameTexture {
        rhi::TextureHandle mTexture{};

        /** What its owner left it in. A texture with contents needs it, or they are lost. */
        rhi::ResourceUsage mInitialUsage{};

        /** For a view such as a plane of a video picture: the texture whose memory it shows. */
        rhi::TextureHandle mStorage{};

        /** For a texture that other graphs use in the same frame: its last use is remembered there. */
        eastl::shared_ptr<FGSharedTextureStorage> mShared{};
    };

    /** A buffer that a frame brings into the graph. */
    struct FGFrameBuffer {
        rhi::BufferHandle mBuffer{};

        /** For a buffer that other graphs use in the same frame: its last use is remembered there. */
        eastl::shared_ptr<FGSharedBufferStorage> mShared{};
    };

    // What is another one from frame to frame. The graph asks right before it plans a frame.
    using FGBufferImportSource = eastl::function<eastl::shared_ptr<FGSharedBufferStorage>()>;
    using FGAccelerationImportSource = eastl::function<eastl::shared_ptr<FGSharedAccelerationStorage>()>;
    using FGTextureListSource = eastl::function<eastl::vector<FGFrameTexture>()>;
    using FGBufferListSource = eastl::function<eastl::vector<FGFrameBuffer>()>;

    /** A resource of a graph: what was asked for, the object itself, and the state it was left in. */
    struct FGResource {
        eastl::string mName{};
        FGResourceHandle mResourceID{};
        FGResourceType mType{ FGResourceType::eInvalid };
        FGResourceDescription mDescription{};

        core::Ref<core::Resource> mResource{};
        FGBarrierHistory mBarrierHistory{};

        /** Of a view: the resource whose memory it shows. Uses and barriers are that one's. */
        FGResourceHandle mStorage{};

        // Storage shared between graphs.
        eastl::shared_ptr<FGSharedBufferStorage> mSharedBuffer{};
        eastl::shared_ptr<FGSharedTextureStorage> mSharedTexture{};
        eastl::shared_ptr<FGSharedAccelerationStorage> mSharedAcceleration{};

        /** What a buffer or texture starts with, until the graph has written it. */
        memory::BufferSpanHandle mContents{};

        /** The contents were written and let go: rebuilding needs them again, from the file or from whoever gave them. */
        bool mIsContentsReleased{};
        filesystem::Path mSourcePath{};

        bool mIsImported{}; /**< It belongs to somebody else. */
        bool mIsDeferredImport{}; /**< A source says each frame which one it is; maybe none. */
        bool mIsOutput{}; /**< It is read outside the graph. */

        /** Registration allocates only this slot; compilation creates its GPU object. */
        bool mNeedsRebuild{ true };

        /** Its memory is shared with others of that kind, so its contents are undefined at the first use of every frame. */
        bool mIsTransient{};

        MKT_NODISCARD auto GetBarrierHistory() -> FGBarrierHistory &;
        MKT_NODISCARD auto GetBarrierHistory() const -> const FGBarrierHistory &;

        /** The state a texture from outside is in when the graph sees it first. Later the graph knows better. */
        auto SetFirstUsage( const rhi::ResourceUsage &usage ) -> void;
    };

    // =================================================
    // Memory shared within a frame
    // =================================================

    /** Inclusive range of frame pass indices during which a transient holds contents. */
    struct FGTransientLifetime {
        core::u32 mFirst{ ~0u };
        core::u32 mLast{};

        auto Include( core::u32 passIndex ) -> void;
        auto Merge( const FGTransientLifetime& other ) -> void;

        MKT_NODISCARD auto IsValid() const -> bool;
        MKT_NODISCARD auto Contains( const FGTransientLifetime& other ) const -> bool;
        MKT_NODISCARD auto Overlaps( const FGTransientLifetime& other ) const -> bool;
    };

    /** Where a transient texture lies. */
    struct FGTransientPlacement {
        core::u32 mBlock{};
        core::usize mOffset{};
        core::usize mSize{};
        FGTransientLifetime mLifetime{};
    };

    /** How much memory transient resources asked for, and how much sharing left of it. */
    struct FGTransientStatistics {
        /** Sum of every transient's own size, i.e. memory without aliasing. */
        core::usize mRequestedBytes{};

        /** Memory actually committed to transient blocks or dedicated textures. */
        core::usize mCommittedBytes{};

        core::u32 mTextureCount{};
        core::u32 mBlockCount{};
        core::u32 mPlacementCount{};

        bool mIsAliasing{};
    };

    /**
     * Places transient textures into shared memory blocks.
     *
     * Textures whose lifetimes do not overlap share memory. Placement is
     * Daxa's: largest first, each at the lowest offset not used by an already
     * placed texture with an overlapping lifetime.
     *
     * Placed lifetimes grow at once to cover every frame, so a changing frame order
     * converges after at most a few re-placements. Lifetimes are positions in one frame
     * order, though: after the order is rebuilt, what an earlier order added only holds
     * memory. Each order therefore also collects its own lifetimes, and once it has stayed
     * for kSettleFrames frames they replace the placed ones if they are tighter.
     */
    class FGTransientAllocator final {
    public:
        /** Frames a frame order must stay before its own lifetimes replace the placed ones. */
        static constexpr core::u32 kSettleFrames{ 120 };

        explicit FGTransientAllocator( rhi::IGpuDevice* device );

        /** False keeps one dedicated allocation per transient (debugging aid). */
        auto SetAliasingEnabled( bool enabled ) -> void;

        auto Register( FGResourceHandle handle, const rhi::TextureCreateDescription& description ) -> void;

        /**
         * Grows placed lifetimes to cover @p lifetimes, re-placing every texture when any grew,
         * and settles on the lifetimes of a frame order that has stayed ( see the class ).
         * @param lifetimes Pass-index lifetimes observed in the current frame order.
         * @param orderVersion Changes whenever the frame order is rebuilt.
         * @returns Textures whose storage changed; the caller publishes them and retires the old ones.
         */
        MKT_NODISCARD auto Update( const ankerl::unordered_dense::map<FGResourceHandle, FGTransientLifetime>& lifetimes, core::u64 orderVersion )
            -> eastl::vector<eastl::pair<FGResourceHandle, rhi::TextureHandle>>;

        MKT_NODISCARD auto IsEmpty() const -> bool;
        MKT_NODISCARD auto IsAliasing() const -> bool;
        MKT_NODISCARD auto IsTransient( FGResourceHandle handle ) const -> bool;

        /** Bytes the transient takes in a block; 0 for anything else. */
        MKT_NODISCARD auto GetSize( FGResourceHandle handle ) const -> core::usize;
        MKT_NODISCARD auto GetStatistics() const -> const FGTransientStatistics&;

        /** Empty for anything that isn't transient. */
        MKT_NODISCARD auto GetPlacement( FGResourceHandle handle ) const -> eastl::optional<FGTransientPlacement>;

        /** Sizes of the shared blocks; empty when nothing shares memory. */
        MKT_NODISCARD auto GetBlockSizes() const -> eastl::vector<core::u64>;

    private:
        // [Internal types]
        struct Entry {
            FGResourceHandle mHandle{};
            rhi::TextureCreateDescription mDescription{};
            rhi::GpuMemoryRequirements mRequirements{};
            FGTransientLifetime mLifetime{};

            // What the current frame order has used so far.
            FGTransientLifetime mOrderLifetime{};

            core::usize mOffset{};
            core::u32 mGroup{};
        };

        struct Group {
            rhi::GpuMemoryClass mClass{ rhi::GpuMemoryClass::eTextures };
            core::u32 mMemoryTypeBits{ ~0u };

            core::usize mAlignment{ 1 };
            core::usize mSize{};
        };

    private:
        // [Internal usage]
        auto Place() -> void;

        MKT_NODISCARD auto CreateTextures() -> eastl::vector<eastl::pair<FGResourceHandle, rhi::TextureHandle>>;

    private:
        rhi::IGpuDevice* mDevice{};

        eastl::vector<Entry> mEntries{};
        eastl::vector<Group> mGroups{};
        ankerl::unordered_dense::map<FGResourceHandle, core::usize> mEntryIndices{};

        FGTransientStatistics mStatistics{};

        bool mAliasingEnabled{ true };
        bool mIsDirty{ true };

        // The frame order mOrderLifetime belongs to, and the frames it has stayed.
        core::u64 mOrderVersion{};
        core::u32 mOrderFrames{};
    };

    // =================================================
    // All of a graph
    // =================================================

    /** The resources of a graph by handle, whether the graph makes them or others bring them in. */
    class FGResources final {
    public:
        static constexpr FGResourceHandle kInvalidResourceHandle{ 0 };

        explicit FGResources( rhi::IGpuDevice *device );

        /** A resource for the graph to make. Its GPU object comes when the graph is compiled. */
        auto Add( FGResourceType type, eastl::string_view name, FGResourceDescription description ) -> FGResource &;

        /** A texture that only lives within a frame, in memory that others of that kind share. */
        auto AddTransient( const rhi::TextureCreateDescription &description ) -> FGResource &;

        /** One that belongs to others. The same object always has the same handle. */
        auto Import( FGResourceType type, core::Ref<core::Resource> resource, eastl::string_view name ) -> FGResource &;

        // Imports whose source is asked each frame.
        MKT_NODISCARD auto ImportBuffer( eastl::string_view name, FGBufferImportSource source ) -> FGBufferHandle;
        MKT_NODISCARD auto ImportAccelerationStructure( eastl::string_view name, FGAccelerationImportSource source ) -> FGAccelerationStructureHandle;
        MKT_NODISCARD auto ImportTextures( eastl::string_view name, FGTextureListSource source ) -> FGTextureListHandle;
        MKT_NODISCARD auto ImportBuffers( eastl::string_view name, FGBufferListSource source ) -> FGBufferListHandle;

        /** Replaces storage without recording GPU work; initialize it in the next pass. */
        auto ReplaceBufferStorage( FGBufferHandle handle, core::usize bytes ) -> void;

        auto SetResource( FGResourceHandle handle, core::Ref<core::Resource> resource ) -> void;

        /** Exchanges the GPU storage and access history behind two handles (history ping-pong).
         * Declarations keep their handles; the next recording sees the other allocation.
         */
        auto SwapResourceStorage( FGResourceHandle first, FGResourceHandle second ) -> void;

        /** Asks for the buffers and ray scenes that others own. What is the same as before keeps its history. */
        auto ResolveImports() -> void;

        /** Asks for the lists of textures and buffers of a frame, in the order they were imported. */
        auto ResolveLists() -> void;

        /** Transient textures have undefined contents at the start of each frame, so their first barrier discards them. */
        auto ResetTransientHistories() -> void;

        /** Lets go of what came in with a list, but not in this frame; returns their handles. */
        MKT_NODISCARD auto ReleaseUnusedImports() -> eastl::vector<FGResourceHandle>;

        /** Calls @p visit with each resource. */
        template<typename Visitor>
        auto ForEach( Visitor &&visit ) const -> void {
            for ( const auto &[handle, resource]: mResources ) {
                visit( *resource );
            }
        }

        MKT_NODISCARD auto Contains( FGResourceHandle handle ) const -> bool;

        MKT_NODISCARD auto Get( FGResourceHandle handle ) -> FGResource &;
        MKT_NODISCARD auto Get( FGResourceHandle handle ) const -> const FGResource &;

        MKT_NODISCARD auto GetBufferMappedAddress( FGBufferHandle handle ) const -> const void *;

        /** Of a view the texture whose memory it shows, otherwise itself. */
        MKT_NODISCARD auto GetStorage( FGResourceHandle handle ) const -> FGResourceHandle;

        /** The state every use of a resource goes through. Names of one storage have the same. */
        MKT_NODISCARD auto GetAccessHistory( FGResourceHandle handle ) const -> const FGBarrierHistory *;

        /** What a source brought in this frame, in its order. */
        MKT_NODISCARD auto GetTextures( FGTextureListHandle list ) const -> const eastl::vector<FGTextureHandle> &;
        MKT_NODISCARD auto GetBuffers( FGBufferListHandle list ) const -> const eastl::vector<FGBufferHandle> &;

        /** The handle of an object that was brought in; kInvalidResourceHandle for any other. */
        MKT_NODISCARD auto Find( const core::Resource *resource ) const -> FGResourceHandle;

        MKT_NODISCARD auto GetTransients() -> FGTransientAllocator &;
        MKT_NODISCARD auto GetTransients() const -> const FGTransientAllocator &;

        /** Allocates larger storage in a preparation pass, returning whether it changed.
         * Does not copy contents or record commands. Restore the complete CPU data in
         * a subsequent upload pass, whose resource declaration transitions the new buffer.
         * The previous allocation goes once no recording uses it.
         */
        MKT_NODISCARD auto GrowBuffer( FGBufferHandle handle, core::usize bytes ) -> bool;
        auto ResizeTexture( FGTextureHandle handle, core::u32 width, core::u32 height ) -> void;

        MKT_NODISCARD auto GetGpuDeviceAddress( FGBufferHandle handle ) -> core::u64;

    private:
        // [Internal types]

        // Imports retired while their native resource lives on, with their last access history.
        // A frame that skips a resource ( a video reference picture between decodes ) would
        // otherwise re-import it as undefined, letting the driver discard its contents.
        struct RetiredImport {
            core::Ref<core::Resource> mResource{};// held, so the address cannot name a new resource
            FGBarrierHistory mHistory{};
        };

        struct TextureList {
            eastl::string mName{};
            FGTextureListSource mSource{};
            eastl::vector<FGTextureHandle> mTextures{};
        };

        struct BufferList {
            eastl::string mName{};
            FGBufferListSource mSource{};
            eastl::vector<FGBufferHandle> mBuffers{};
        };

        // Lists of both kinds, in the order they were imported: true for textures.
        using ListOrder = eastl::vector<eastl::pair<bool, core::u32>>;

    private:
        // [Internal usage]

        /** The access history of an import is kept while the object lives on, and restored when it comes in again. */
        auto Free( FGResourceHandle handle ) -> void;
        auto PruneRetiredImports() -> void;
        auto Allocate( FGResourceType type, core::Resource *resource = nullptr ) -> FGResource &;

        auto ResolveTextures( TextureList &list ) -> void;
        auto ResolveBuffers( BufferList &list ) -> void;

        /** An import of this frame. It goes again when a frame comes without it, unless it was there before. */
        auto ImportForFrame( FGResourceType type, core::Ref<core::Resource> resource, eastl::string_view name ) -> FGResource &;
        auto RefreshImportedResource( FGResource &entry, core::Ref<core::Resource> resource ) -> void;

    private:
        rhi::IGpuDevice *mDevice{};

        mutable std::mutex mResourceMutex{};

        eastl::atomic<core::u32> mResourceCount{};

        ankerl::unordered_dense::map<core::Resource *, FGResourceHandle> mImportedResources{};
        ankerl::unordered_dense::map<FGResourceHandle, eastl::unique_ptr<FGResource>> mResources{};
        ankerl::unordered_dense::map<FGResourceHandle, FGBufferImportSource> mBufferImports{};
        ankerl::unordered_dense::map<FGResourceHandle, FGAccelerationImportSource> mAccelerationImports{};

        ankerl::unordered_dense::map<core::Resource *, RetiredImport> mRetiredImports{};

        eastl::vector<TextureList> mTextureLists{};
        eastl::vector<BufferList> mBufferLists{};
        ListOrder mListOrder{};

        // What came in with a list, and what of it did in this frame.
        ankerl::unordered_dense::set<FGResourceHandle> mFrameImports{};
        ankerl::unordered_dense::set<FGResourceHandle> mUsedFrameImports{};

        FGTransientAllocator mTransients;
    };

    /** CPU resource preparation only; GPU writes remain declared graph passes. */
    class FGResourcePreparationContext final {
    public:
        explicit FGResourcePreparationContext( FGResources &resources );

        auto ReplaceBufferStorage( FGBufferHandle buffer, core::usize bytes ) -> void;
        auto EnsureBufferCapacity( FGBufferHandle buffer, core::usize bytes ) -> bool;

        /** Gives a texture other storage when it has another size; its contents are lost. */
        auto ResizeTexture( FGTextureHandle texture, core::u32 width, core::u32 height ) -> void;

        /** Retrieves the current allocation's device address after sizing.
         * @param buffer Graph-local handle resolved by the owning graph.
         * @return Device address, valid until the backing allocation is replaced.
         */
        MKT_NODISCARD auto GetDeviceBufferAddress( FGBufferHandle buffer ) -> rhi::DeviceAddress;

    private:
        FGResources &mResources;
    };

}// namespace mikoto::graphics

#endif// MIKOTO_FRAME_GRAPH_FG_RESOURCES_HH
