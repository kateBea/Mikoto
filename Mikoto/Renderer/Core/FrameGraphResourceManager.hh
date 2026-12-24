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

#ifndef MIKOTO_RENDERER_CORE_FRAME_GRAPH_RESOURCE_MANAGER_HH
#define MIKOTO_RENDERER_CORE_FRAME_GRAPH_RESOURCE_MANAGER_HH

#include <mutex>

#include <ankerl/unordered_dense.h>

#include <EASTL/atomic.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::renderer {

    /** Makes, keeps and releases the resources of a graph. */
    class FGResourceManager final {
    public:
        static constexpr FGResourceHandle kInvalidResourceHandle{ 0 };

        explicit FGResourceManager( renderer::rhi::IGpuDevice *device );

        /** Replaces storage without recording GPU work; initialize it in the next pass. */
        auto ReplaceBufferStorage( FGBufferHandle handle, core::usize bytes ) -> void;

        auto SetResource( FGResourceHandle handle, core::Ref<core::Resource> resource ) -> void;

        /** Exchanges the GPU storage and access history behind two handles (history ping-pong).
         * Declarations keep their handles; the next recording sees the other allocation.
         */
        auto SwapResourceStorage( FGResourceHandle first, FGResourceHandle second ) -> void;
        /** Resolves external allocations before recording; unchanged sources preserve history. */
        auto ResolveImports() -> void;

        /** Drops kept histories whose native resource nothing else holds any more; the resource
         * itself retires through GetReplacedResources, after the GPU is done with it. */
        auto PruneRetiredImports() -> void;

        /** Returns and clears the replaced allocations for fence-based descriptor retirement. */
        MKT_NODISCARD auto GetReplacedResources() -> eastl::vector<core::Ref<core::Resource>>;
        MKT_NODISCARD auto IsResourceReferenced( const core::Resource *resource ) const -> bool;

        MKT_NODISCARD auto Get( FGResourceHandle handle ) -> FGResource &;
        MKT_NODISCARD auto Get( FGResourceHandle handle ) const -> const FGResource &;

        MKT_NODISCARD auto GetBufferMappedAddress( FGBufferHandle handle ) const -> const void *;

        /** Frees a resource record. An import's access history is kept while its native
         * resource lives on, and restored when the same resource is imported again. */
        MKT_NODISCARD auto Free( FGResourceHandle name ) -> bool;

        MKT_NODISCARD auto Allocate( FGResourceType type, core::Resource *resource = nullptr ) -> FGResource &;

        /** Allocates larger storage in a preparation pass, returning whether it changed.
         * Does not copy contents or record commands. Restore the complete CPU data in
         * a subsequent upload pass, whose resource declaration transitions the new buffer.
         * Submitted recordings retain the previous allocation until completion.
         */
        MKT_NODISCARD auto GrowBuffer( FGBufferHandle handle, core::usize bytes ) -> bool;

        MKT_NODISCARD auto GetGpuDeviceAddress( FGBufferHandle handle ) -> core::u64;

        MKT_NODISCARD auto ImportBuffer( FGBufferImportSource source ) -> FGBufferHandle;
        MKT_NODISCARD auto ImportAccelerationStructure( FGAccelerationImportSource source ) -> FGAccelerationStructureHandle;

    private:
        // [Internal types]

        // Imports retired while their native resource lives on, with their last access history.
        // A frame that skips a resource ( a video reference picture between decodes ) would
        // otherwise re-import it as undefined, letting the driver discard its contents.
        struct RetiredImport {
            core::Ref<core::Resource> mResource{};// held, so the address cannot name a new resource
            FGBarrierHistory mHistory{};
        };

    private:
        // [Internal usage]
        auto RefreshImportedResource( FGResource &entry, core::Ref<core::Resource> resource ) -> void;

    private:
        renderer::rhi::IGpuDevice *mDevice{};

        mutable std::mutex mResourceMutex{};

        eastl::atomic<core::u32> mResourceCount{};

        ankerl::unordered_dense::map<core::Resource *, FGResourceHandle> mImportedResources{};
        ankerl::unordered_dense::map<FGResourceHandle, eastl::unique_ptr<FGResource>> mResources{};
        eastl::vector<core::Ref<core::Resource>> mReplacedResources{};
        ankerl::unordered_dense::map<FGResourceHandle, FGBufferImportSource> mBufferImports{};
        ankerl::unordered_dense::map<FGResourceHandle, FGAccelerationImportSource> mAccelerationImports{};

        ankerl::unordered_dense::map<core::Resource *, RetiredImport> mRetiredImports{};
    };
    /** CPU resource preparation only; GPU writes remain declared graph passes. */
    class FGResourcePreparationContext final {
    public:
        explicit FGResourcePreparationContext( FGResourceManager &resources );

        auto ReplaceBufferStorage( FGBufferHandle buffer, core::usize bytes ) -> void;
        auto EnsureBufferCapacity( FGBufferHandle buffer, core::usize bytes ) -> bool;

        /** Retrieves the current allocation's device address after sizing.
         * @param buffer Graph-local handle resolved by the owning graph.
         * @return Device address, valid until the backing allocation is replaced.
         */
        MKT_NODISCARD auto GetDeviceBufferAddress( FGBufferHandle buffer ) -> rhi::DeviceAddress;

    private:
        FGResourceManager &mResources;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_FRAME_GRAPH_RESOURCE_MANAGER_HH
