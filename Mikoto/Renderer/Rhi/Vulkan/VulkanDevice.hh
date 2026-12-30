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

#ifndef MIKOTO_RENDERER_RHI_VULKAN_VULKAN_DEVICE_HH
#define MIKOTO_RENDERER_RHI_VULKAN_VULKAN_DEVICE_HH

#include <mutex>

#include <EASTL/atomic.h>
#include <EASTL/deque.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/functional.h>
#include <EASTL/memory.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <volk.h>

#include <ankerl/unordered_dense.h>

#if defined( MIKOTO_ENABLE_TRACY )
#include <tracy/tracy/TracyVulkan.hpp>
#endif

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>

#include <Memory/Allocator.hh>
#include <Memory/MemoryArena.hh>
#include <Memory/LinearAllocator.hh>
#include <Memory/FreeListAllocator.hh>

#include <Filesystem/Path.hh>


#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/SubmittedWork.hh>
#include <Renderer/Rhi/ShaderTable.hh>
#include <Renderer/Rhi/CommandList.hh>

#include <Renderer/Rhi/Vulkan/VulkanDlss.hh>
#include <Renderer/Rhi/Vulkan/VulkanBuffer.hh>
#include <Renderer/Rhi/Vulkan/VulkanShader.hh>
#include <Renderer/Rhi/Vulkan/VulkanTexture.hh>
#include <Renderer/Rhi/Vulkan/VulkanHelpers.hh>
#include <Renderer/Rhi/Vulkan/VulkanInstance.hh>
#include <Renderer/Rhi/Vulkan/VulkanPipeline.hh>
#include <Renderer/Rhi/Vulkan/VulkanSwapchain.hh>
#include <Renderer/Rhi/Vulkan/VulkanQueryPool.hh>
#include <Renderer/Rhi/CrashReporter.hh>
#include <Renderer/Rhi/DescriptorHeap.hh>
#include <Renderer/Rhi/IndexPool.hh>
#include <Renderer/Rhi/RecordedUsages.hh>
#include <Renderer/Rhi/ResourceLifetimes.hh>
#include <Renderer/Rhi/Vulkan/VulkanMemoryAllocator.hh>

namespace mikoto::renderer::vulkan {
    class AccelerationStructure;
    class OpacityMicromap;

    class Fence final : public rhi::IFence {
    public:
        explicit Fence( core::u64 initialValue );

        MKT_NODISCARD operator VkSemaphore() const;

        auto SetDebugName( eastl::string_view name ) -> void override;

        MKT_NODISCARD auto GetCompletionValue() const -> core::u64 override;

        MKT_NODISCARD auto Signal( core::u64 fenceValue ) -> bool override;
        MKT_NODISCARD auto Wait( core::u64 fenceValue, core::u64 timeoutMs ) -> bool override;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType ) const -> rhi::Object override;

        ~Fence() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        mutable core::u64 mTimeline{};
        VkSemaphore mSemaphore{ VK_NULL_HANDLE };
    };

    class BinarySemaphore final : public rhi::DeviceObject {
    public:
        explicit BinarySemaphore() = default;

        using renderer::rhi::DeviceObject::Initialize;

        MKT_NODISCARD operator VkSemaphore() const;

        auto SetDebugName( eastl::string_view name ) -> void override;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        ~BinarySemaphore() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        VkSemaphore mSemaphore{ VK_NULL_HANDLE };
    };
    using BinarySemaphoreHandle = core::Ref<BinarySemaphore>;

    struct GpuUploadAllocation {
        rhi::IBuffer* mBuffer{};

        // This is the mapped address we should be writing to,
        // it corresponds to the beginning of the slice or
        // range that was given to this allocation.
        // You do not need to offset into it or anything
        void* mMappedMemory{};

        // Size of this sub-allocation
        core::usize mSize{};

        // Specifies the offset of this allocation within the large
        // buffer it was allocated from
        core::usize mOffset{};

        // Metadata to track usage
        memory::Allocation mAllocation{};
        eastl::atomic_flag mInUse{ true };
    };

    // Manages intermediate buffers that are used to upload data from CPU
    // to CPU, whenever we want to upload data from the CPU to the GPU
    // if the GPU buffer is not writeable from CPU we copy to this intermediate buffer
    // and issue a copy command. In order to implement this we can use a first fit or best fit
    // allocator approach, see the GeometryAllocator in the MeshCulling.hh file
    // we can just have a huge chunk that grows as we need??
    class GpuUploadManager final {
    public:
        explicit GpuUploadManager( rhi::IGpuDevice* device );

        auto ReclaimMemory() -> void;
        auto SubAllocate( core::usize byteSize, core::usize alignment = 4 ) -> GpuUploadAllocation*;

        ~GpuUploadManager();

    private:
        // [Internal types]
        struct StagingAllocation {
            rhi::BufferHandle mBuffer{};
            eastl::unique_ptr<memory::MemoryArena<rhi::IBuffer, memory::FreeListFirstFitAllocator>> mMemoryArena{};
        };

        static constexpr core::u32 kMaxBuffers{ 32 };
        static constexpr core::u32 kMaxSubAllocations{ 100 };

    private:
        // [Internal usage]
        auto TakeBack() -> void;
        auto CreateSubAllocation( rhi::IBuffer* buffer ) -> GpuUploadAllocation*;
        auto CreateBuffer( core::usize minimumSize = MKT_MEGABYTES( 512 ) ) -> StagingAllocation*;

    private:
        std::mutex mMutex{};

        rhi::IGpuDevice* mDevice{};
        ankerl::unordered_dense::map<rhi::IBuffer*, eastl::unique_ptr<StagingAllocation>> mBuffers{};
        ankerl::unordered_dense::map<rhi::IBuffer*, eastl::fixed_vector<eastl::unique_ptr<GpuUploadAllocation>, kMaxSubAllocations>> mSubAllocations{};
    };

    struct RecordingContext {
        rhi::CommandListStatistics mStatistics{};

        core::u64 mSubmissionID{};
        VkCommandPool mCommandPool{};
        VkCommandBuffer mCommandBuffer{};

#if defined( MIKOTO_ENABLE_TRACY )
        eastl::shared_ptr<tracy::VkCtx> mGpuProfiler{};
#endif

        // Its number in the device's ResourceLifetimes; zero once it ended.
        core::u64 mNumber{};
        rhi::RecordedUsages mUsages{};

        // Suballocations that I'm currently using
        eastl::fixed_vector<GpuUploadAllocation*, 10> mInFlightSubAllocations{};
    };

    class CommandList final : public rhi::ICommandList {
    public:
        explicit CommandList( rhi::QueueType queueType, rhi::IQueue* queue, core::u32 familyIndex );

        MKT_NODISCARD operator VkCommandBuffer() const;

        auto Close() -> void override;
        auto Open( const rhi::CommandListBeginDescription& desc ) -> void override;

        auto SetDebugName( eastl::string_view name ) -> void override;

        auto SetBarrier( const rhi::BarrierDescription& description ) -> void override;

        auto ReleaseResource( const rhi::BufferBarrierDescription& description, rhi::IQueue* destQueue ) -> void override;
        auto AcquireResource( const rhi::BufferBarrierDescription& description, rhi::IQueue* sourceQueue ) -> void override;

        auto ReleaseResource( const rhi::TextureBarrierDescription& description, rhi::IQueue* destQueue ) -> void override;
        auto AcquireResource( const rhi::TextureBarrierDescription& description, rhi::IQueue* sourceQueue ) -> void override;

        auto SetClearColor( rhi::ITexture* renderTarget, rhi::Color color ) -> void override;

        auto Copy( rhi::IBuffer* src, rhi::ITexture* dest, eastl::span<const rhi::BufferTextureRegion> regions ) -> void override;
        auto Write( rhi::ITexture* texture, const void* data, core::usize byteSize ) -> void override;
        auto Copy( rhi::ITexture* src, const rhi::TextureSlice& srcSlice, rhi::ITexture* dest, const rhi::TextureSlice& destSlice ) -> void override;

        auto Resolve( renderer::rhi::ITexture* src, const renderer::rhi::TextureSlice& srcSlice, renderer::rhi::ITexture* dest, const renderer::rhi::TextureSlice& destSlice ) -> void override;

        auto Copy( rhi::IBuffer* src, rhi::IBuffer* dest ) -> void override;
        auto Write( rhi::IBuffer* buffer, const void* data, core::usize byteSize ) -> void override;
        auto Copy( rhi::IBuffer* src, core::usize srcOffset, rhi::IBuffer* dest, core::usize destOffset, core::usize byteSize ) -> void override;
        auto Write( rhi::IBuffer* buffer, core::usize destOffset, const void* data, core::usize byteSize ) -> void override;

        auto Copy( rhi::IBuffer* dest, rhi::ITexture* src ) -> void override;
        auto Copy( rhi::IBuffer* dest, rhi::ITexture* src, const renderer::rhi::TextureSlice& srcSlice ) -> void override;

        auto EndRenderPass() -> void override;
        auto BeginRenderPass( rhi::RenderPassDescription& state ) -> void override;

        auto BindPipeline( rhi::IPipeline* pipeline ) -> void override;

        // I am not sure if I wanna have these because the viewport is set on the images we
        // render to so it makes more sense to tie them to the graphics state when we specify the render targets
        auto SetViewport( eastl::span<const rhi::Viewport> viewports ) -> void override;
        auto SetScissors( eastl::span<const rhi::Rect> scissorRects ) -> void override;
        auto SetViewportState( const rhi::ViewportState& vs ) -> void override;

        auto SetPolygonLineWidth( core::f32 width ) -> void override;

        auto BindIndexBuffer( rhi::IBuffer* buffer ) -> void override;
        auto BindIndirectBuffer( rhi::IBuffer* buffer ) -> void override;
        auto BindVertexBuffer( const rhi::VertexBufferBinding& binding ) -> void override;
        auto BindVertexBuffers( eastl::span<const rhi::VertexBufferBinding> bindings ) -> void override;

        auto BindPipelineResources( const rhi::BindResourcesDescription& desc ) -> void override;

        auto Draw( const rhi::DrawArguments& args ) -> void override;
        auto DrawIndexed( const rhi::DrawArguments& args ) -> void override;

        auto DrawIndirect( core::u32 offset, core::u32 drawCount ) -> void override;
        auto DrawIndexedIndirect( core::u32 offset, core::u32 drawCount ) -> void override;
        auto DrawIndexedIndirectCount( rhi::IBuffer *countBuffer, core::u32 offset, core::u32 countOffset, core::u32 maxDrawCount ) -> void override;

        auto DispatchMeshIndirect( rhi::IBuffer *arguments, core::u32 offset ) -> void override;
        auto DispatchMesh( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void override;

        auto Dispatch( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void override;
        auto DispatchIndirect( renderer::rhi::IBuffer *arguments, core::u32 offset ) -> void override;

        auto DispatchRays( const rhi::RayTracingDispatchDescription& desc ) -> void override;

        auto BindShaderTable( rhi::IShaderTable* table ) -> void override;

        auto SetPushConstants( rhi::IPipelineLayout* pipelineLayout, const void* data, core::usize byteSize, rhi::ShaderFlags visibility ) -> void override;

        auto EndDebugLabel() -> void override;
        auto BeginDebugLabel( eastl::string_view name, rhi::Color color ) -> void override;

        auto CollectGpuProfile() -> void override;
        auto EndGpuProfileZone() -> void override;
        auto BeginGpuProfileZone( eastl::string_view name, std::source_location source ) -> void override;

        auto EndQuery( rhi::IQueryPool* pool, core::u32 index ) -> void override;
        auto BeginQuery( rhi::IQueryPool* pool, core::u32 index ) -> void override;

        auto WriteTimestamp( rhi::IQueryPool* pool, core::u32 index ) -> void override;


        auto Build( eastl::span<const rhi::AccelStructureBuild> builds ) -> void override;
        auto Compact( rhi::IAccelerationStructure *source, rhi::IAccelerationStructure *destination ) -> void override;
        auto MeasureClusters( eastl::span<const rhi::ClusterGeometry> clusters, rhi::IBuffer *sizes ) -> void override;
        auto BuildClusters( eastl::span<const rhi::ClusterGeometry> clusters ) -> void override;
        auto WriteInstances( rhi::IAccelerationStructure *scene, eastl::span<const rhi::PartitionedInstance> instances ) -> void override;
        auto WriteCompactedSizes( eastl::span<rhi::IAccelerationStructure *const> structures, rhi::IQueryPool *pool, core::u32 first ) -> void override;
        auto DecodeVideo( const rhi::VideoDecodeDescription& description ) -> void override;
        auto WriteVideoPicture( rhi::IVideoSurface* picture, rhi::ITexture* luma, rhi::ITexture* chroma ) -> void override;
        auto EncodeVideo( const rhi::VideoEncodeDescription& description ) -> void override;
        auto ReadVideoPicture( rhi::IVideoEncoder* encoder, core::u32 slot ) -> void override;

        auto ReleaseCompletedResources() -> void override;
        auto ValidateSubmission( const rhi::IQueue* queue ) const -> void;
        auto MarkExecuted( rhi::IQueue* queue, core::u64 submissionID ) -> void;

        /** The last recording's number in the device's ResourceLifetimes. */
        MKT_NODISCARD auto GetRecording() const -> core::u64;

        MKT_NODISCARD auto GetCrashMarkers() const -> eastl::span<const rhi::CrashLog::Marker>;

        MKT_NODISCARD auto GetStatistics() const -> const rhi::CommandListStatistics & override;

        MKT_NODISCARD auto GetResourceUsage( const rhi::DeviceObject *resource ) const -> eastl::optional<rhi::ResourceUsage> override;
        MKT_NODISCARD auto GetTextureUsage( const rhi::ITexture *texture, const rhi::TextureSubresourceSet &range ) const -> eastl::optional<rhi::ResourceUsage> override;

        MKT_NODISCARD auto GetQueueType() const -> rhi::QueueType override;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        MKT_NODISCARD auto InitializeDenoiser( rhi::DenoiserBase *denoiser ) -> bool override;
        MKT_NODISCARD auto DispatchDenoiser( rhi::DenoiserBase *denoiser, const rhi::DenoiserDispatch &dispatch ) -> rhi::DenoiserResult override;

        ~CommandList() override;

    private:
        // [Internal types]
#if defined( MIKOTO_ENABLE_TRACY )
        struct GpuProfileZone;
#endif

        // We picked 5 at most, but can grow if needed
        // there are generally 3 frames in flight at most, more
        // may introduce unnecessary latency. With 4 we could be sure
        // that we will have at least one command buffer we can recycle
        // because GPU has finished executing its commands
        static constexpr core::u32 kMaxRecordingContext{ 5 };

    private:
        // [Internal usage]
        auto BuildOpacityMicromap( OpacityMicromap& micromap ) -> void;
        /** Builds that share a scratch buffer, between two barriers. */
        auto BuildTogether( eastl::span<const rhi::AccelStructureBuild> builds ) -> void;
        /** Bottom levels of type eClusters, side by side. */
        auto BuildFromClusters( eastl::span<AccelerationStructure* const> structures ) -> void;
        auto RecordClusters( eastl::span<const rhi::ClusterGeometry> clusters, rhi::IBuffer* sizes ) -> void;
        /** A buffer with these bytes, for as long as the recording needs it. */
        MKT_NODISCARD auto StageBuildInput( eastl::string_view name, eastl::span<const core::ubyte> bytes ) -> rhi::DeviceAddress;
        /** Aligned memory that builds work in, for as long as the recording needs it. */
        MKT_NODISCARD auto GetBuildScratch( VkDeviceSize bytes, VkDeviceSize alignment ) -> rhi::DeviceAddress;
        /** Orders builds, copies and size queries of acceleration structures with everything around them. */
        auto SetAccelStructureBarrier() -> void;
        auto SetBarrier( const rhi::BufferBarrierDescription& ) -> void;
        auto SetBarrier( const rhi::TextureBarrierDescription& ) -> void;

        /** Checks a query for this recording. */
        auto GetQueryPool( rhi::IQueryPool* pool, core::u32 index ) -> const QueryPool&;

        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto ClearState() -> void;
        auto ClearState( RecordingContext& context ) -> void;

        /** Every command that names an object asks: is this recording, and does somebody still hold the object? */
        auto CheckUse( const rhi::DeviceObject* resource ) const -> void;

        // Where the GPU leaves off when it crashes.
        auto SetCheckpoint( rhi::CrashLog::Marker marker ) -> void;

    private:
        rhi::IQueue* mQueue{};
        rhi::IBuffer* mIndirectBuffer{};

#if defined( MIKOTO_ENABLE_TRACY )
        eastl::unique_ptr<GpuProfileZone> mGpuProfileZone{};
#endif

        core::u32 mQueueFamilyIndex{};
        // Cleared on Open and non-ray binds.
        rhi::RayTracingPipeline* mBoundRayTracingPipeline{};
        rhi::IShaderTable* mBoundShaderTable{};

        VkCommandBuffer mCurrentCommandBuffer{};

        GpuUploadManager* mUploadManager{ nullptr };

        core::u32 mRecordingContextIndex{};
        eastl::vector<RecordingContext> mRecordingContext{};

        mutable std::mutex mRecordingMutex{};

        bool mRecording{ false };
        bool mReadyForSubmission{ false  };
        bool mIsRenderScopeActive{ false };

        rhi::QueueType mQueueType{ rhi::QueueType::eInvalid };
        core::u32 mSelfManagedCommandListCount{ 4 };

        // For debug
        rhi::Color mLabelColor{};
        eastl::string mRecordingScopeName{};
        eastl::string mRenderingScopeName{};
        rhi::CrashLabels mCrashLabels{};
    };

    // Every Queue is a unique VkQueue this is very important
    // cause submission to a queue via ExecuteCommands is required to be thread safe
    // bye the RHI, to guarantee that every instance of Queue musts protect its own VkQueue object
    class Queue final : public rhi::IQueue {
    public:
        explicit Queue( rhi::QueueType type, rhi::QueueOpSupportFlags opFlags, core::u32 queueFamilyIndex, core::u32 queueIndex = 0 );

        // Conversion operators
        operator core::u32() const;// Queue family index
        operator VkQueue() const;  // Logical queue

        auto ExecuteCommandLists( const renderer::rhi::SubmitInfo& submitInfo ) -> void override;

        // Vulkan Specifics
        auto WaitCompletionValue( core::u64 value ) -> void;

        // We still specify queue type because this queue might be a graphics queue
        // but still support transfer operations
        auto AllocateCmdList( rhi::QueueType type ) -> renderer::rhi::CommandListHandle;

        auto WaitIdle() -> void;

        /** Lets go of the command lists and fences the GPU Device is done with. */
        auto CollectGarbage() -> void;

        MKT_NODISCARD auto GetType() const -> rhi::QueueType override;
        MKT_NODISCARD auto GetOpSupportFlags() const -> rhi::QueueOpSupportFlags override;
        MKT_NODISCARD auto GetPendingSubmissionCount() const -> core::usize override;
        MKT_NODISCARD auto GetTimestampCalibration() const -> rhi::TimestampCalibration override;

        MKT_NODISCARD auto GetCurrentTimeline() -> core::u64;

        MKT_NODISCARD auto Present( const VkPresentInfoKHR& info ) -> VkResult;

        MKT_NODISCARD auto GetQueue() const -> VkQueue;
        MKT_NODISCARD auto GetQueueIndex() const -> core::u32;
        MKT_NODISCARD auto GetFamilyIndex() const -> core::u32;

        ~Queue() override;

    protected:
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        // [Internal constants]
        friend class CommandList;

        static constexpr core::u32 kMaxSubmits{ 115 };

    private:
        // [Internal usage]
#if defined( MIKOTO_ENABLE_TRACY )
        auto InitializeGpuProfiler( core::u64 connection ) -> void;
#endif

    private:
#if defined( MIKOTO_ENABLE_TRACY )
        eastl::shared_ptr<tracy::VkCtx> mGpuProfiler{};
        eastl::optional<core::u64> mGpuProfilerConnection{};
#endif

        core::u32 mFamilyIndex{ 0 };
        core::u32 mQueueIndex{ 0 };

        core::f32 mPriority{ 1.0f };
        VkQueue mQueue{ VK_NULL_HANDLE };

        rhi::QueueType mType{ rhi::QueueType::eInvalid };
        rhi::QueueOpSupportFlags mOpSupportFlags{ rhi::QueueOpSupportFlagsBits::Graphics };

        eastl::atomic<core::u64> mTimelineValue{};
        rhi::FenceHandle mTimelineSemaphore{};

        std::mutex mSubmissionMutex{};
        rhi::SubmittedWork mSubmittedWork{};

        // For debug
        eastl::string mSubmissionLabel{};
        rhi::Color mSubmissionLabelColor{};
    };

    // -------------------------------------------------
    // Initial implementation taken from https://github.com/vblanco20-1/Vulkan-Descriptor-Allocator.git
    // and adapted to Mikoto environment
    // -------------------------------------------------
    class IDescriptorAllocatorPool;

    // initialization ------------------
    // create an allocator pool. Its recommended you store it on a unique_ptr
    // allocator_pool = vke::DescriptorAllocatorPool::Create(device, numFrames);
    //
    // when allocating new VkDescriptorPools, it will now reserve 3 uniform buffer descriptors per descriptor set.
    // allocator_pool->SetPoolSizeMultiplier(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,3.f /* multiplier*/) = 0;
    //
    //
    // //when rendering ------------------
    // //get an allocator handle. This is thread safe,
    // //but can be expensive as it will allocate new VkDescriptorPools if there are no reusable ones.
    // //Its recommended to create them only on a per-task basis.
    // auto allocator_handle = allocator_pool->GetAllocator();
    //
    // VkDescriptorSet newSet;
    // if( allocator_handle.Allocate(descriptorLayout,newSet)) {
    //     //if it returns true, the allocation succeeded and now you can use the newly allocated set.
    // }
    //
    // once per frame
    // this will update the internal state to the next frame.
    // By doing this, the allocator will cycle its frames (numFrames).
    // When a frame is reused, it will clear those descriptor pools for reuse.
    // Don't keep allocator handles alive when calling Flip
    // allocator_pool->Flip();
    struct DescriptorAllocatorHandle {
        friend class IDescriptorAllocatorPool;
        DescriptorAllocatorHandle() = default;
        auto operator=( const DescriptorAllocatorHandle& ) -> DescriptorAllocatorHandle& = delete;

        ~DescriptorAllocatorHandle();
        DescriptorAllocatorHandle( DescriptorAllocatorHandle&& other ) noexcept;
        auto operator=( DescriptorAllocatorHandle&& other ) noexcept -> DescriptorAllocatorHandle&;

        //return this handle to the pool. Will make this handle orphaned
        auto Return() -> void;

        //allocate new descriptor. handle has to be valid
        //returns true if allocation succeeded, and false if it didn't
        //will mutate the handle if it requires a new vkDescriptorPool
        MKT_NODISCARD auto Allocate( const VkDescriptorSetLayout& layout, VkDescriptorSet& builtSet ) -> bool;

        IDescriptorAllocatorPool* mOwnerPool{};
        VkDescriptorPool mDescriptorPool{};
        core::i8 mPoolIndex{};
    };

    class IDescriptorAllocatorPool {
    public:
        //not thread safe
        //switches default allocators to the next frame. When frames loop it will reset the descriptors of that frame
        virtual auto Flip() -> void = 0;

        //not thread safe
        //override the pool size for a specific descriptor type. This will be used new pools are allocated
        virtual auto SetPoolSizeMultiplier( VkDescriptorType type, float multiplier ) -> void = 0;

        //thread safe, uses lock
        //get handle to use when allocating descriptors
        MKT_NODISCARD virtual auto GetAllocator() -> DescriptorAllocatorHandle = 0;

        MKT_NODISCARD static auto Create( const VkDevice& device, core::i32 nFrames = 3 ) -> eastl::unique_ptr<IDescriptorAllocatorPool>;

        virtual ~IDescriptorAllocatorPool() = default;
    };

    struct DescriptorLayoutBuilder {
        eastl::vector<VkDescriptorSetLayoutBinding> mBindings{};

        auto Build( const void* pNext = nullptr, VkDescriptorSetLayoutCreateFlags flags = 0 ) const -> VkDescriptorSetLayoutCreateInfo;
        // if the descriptor is an array arraySize != -1
        auto WithBinding( core::u32 binding, VkDescriptorType type, core::i32 arraySize, VkShaderStageFlags shaderStages ) -> DescriptorLayoutBuilder&;
    };

    struct DescriptorWriter final {
        // Keep descriptor payloads stable until UpdateSet consumes the writes.
        eastl::vector<VkWriteDescriptorSet> mWrites{};
        eastl::deque<VkDescriptorImageInfo> mImageInfos{};
        eastl::deque<VkDescriptorBufferInfo> mBufferInfos{};
        eastl::deque<VkAccelerationStructureKHR> mAccelerationStructures{};
        eastl::deque<VkWriteDescriptorSetAccelerationStructureKHR> mAccelerationInfos{};

        VkShaderStageFlags mShaderStages{};

        auto WriteSampler( core::u32 binding, VkSampler sampler, core::u32 arrayIndex = 0 ) -> DescriptorWriter&;
        auto WriteAccelerationStructure( core::u32 binding, VkAccelerationStructureKHR structure, core::u32 arrayIndex = 0 ) -> DescriptorWriter&;
        auto WriteBuffer( core::u32 binding, VkBuffer buffer, core::usize size, core::usize offset, VkDescriptorType type, core::u32 arrayIndex = 0 ) -> DescriptorWriter&;
        auto WriteImage( core::u32 binding, VkImageView image, VkDescriptorType type, VkImageLayout layout, core::u32 arrayIndex = 0 ) -> DescriptorWriter&;

        auto SetVisibility( VkShaderStageFlags visibility ) -> DescriptorWriter&;

        auto Clear() -> void;
        auto UpdateSet( VkDevice device, VkDescriptorSet set ) -> void;
    };

    class BindingLayout final : public rhi::IBindingLayout {
    public:
        explicit BindingLayout( const rhi::BindingLayoutDescription& desc );
        explicit BindingLayout( const rhi::DescriptorTableLayoutDescription& desc );

        MKT_NODISCARD operator VkDescriptorSetLayout() const;

        auto SetDebugName( eastl::string_view name ) -> void override;

        MKT_NODISCARD auto IsBindless() const -> bool override;
        MKT_NODISCARD auto GetRegisterSpace() const -> core::u32 override;
        MKT_NODISCARD auto GetBindlessLayoutDesc() const -> const rhi::DescriptorTableLayoutDescription&;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        ~BindingLayout() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        core::u32 mSetIndex{};
        bool mIsBindless{ false };

        rhi::BindingLayoutDescription mBindingLayoutDesc{};
        rhi::DescriptorTableLayoutDescription mBindlessLayoutDesc{};

        VkDescriptorSetLayout mDescriptorSetLayout{};
        VkDescriptorSetLayoutCreateInfo mCreateInfo{};
    };

    class DescriptorTable : public rhi::IDescriptorTable {
    public:
        explicit DescriptorTable( rhi::BindingLayoutHandle setLayout );

        auto SetDebugName( eastl::string_view name ) -> void override;

        auto FreeIndex( core::u32 slot, rhi::DescriptorTableIndex index ) -> void;
        MKT_NODISCARD auto AllocateIndex( core::u32 slot ) -> rhi::DescriptorTableIndex;

        MKT_NODISCARD auto GetBindingLayout() const -> rhi::BindingLayoutHandle override;

        MKT_NODISCARD auto GetCapacity( core::u32 slot ) const -> core::u32 override;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        ~DescriptorTable() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        // A pool of its own, as large as the layout says.
        VkDescriptorPool mDescriptorPool{};
        VkDescriptorSet mDescriptorSet{};

        std::mutex mIndicesMutex{};
        ankerl::unordered_dense::map<core::u32, rhi::IndexPool> mIndices{};// by slot

        rhi::BindingLayoutHandle mBindingLayout{};
    };

    class BindingTable : public rhi::IBindingTable {
    public:
        explicit BindingTable( const rhi::BindingTableDescription& desc, rhi::BindingLayoutHandle layout );

        auto SetDebugName( eastl::string_view name ) -> void override;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        ~BindingTable() override;

    protected:
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        VkDescriptorSet mDescriptorSet{};
        VkDescriptorSetAllocateInfo mCreateInfo{};

        DescriptorAllocatorHandle mDescriptorAllocatorHandle{};

        rhi::BindingLayoutHandle mBindingLayout{};
        rhi::BindingTableDescription mBindingDescription{};
        eastl::vector<rhi::DeviceObjectHandle> mResources{};
    };

    class InputLayout : public rhi::IInputLayout {
    public:
        explicit InputLayout( const rhi::InputLayoutCreateDescription& desc );

        MKT_NODISCARD auto GetVertexBindingDesc() const -> const eastl::fixed_vector<VkVertexInputBindingDescription, rhi::kMaxVertexBindings>&;
        MKT_NODISCARD auto GetVertexAttributesDesc() const -> const eastl::fixed_vector<VkVertexInputAttributeDescription, rhi::kMaxVertexAttributes>&;

        MKT_NODISCARD auto GetNumAttributes() const -> core::u32 override;
        MKT_NODISCARD auto GetAttributeDescription( core::u32 index ) const -> const rhi::VertexAttributeDescription& override;

        ~InputLayout() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        rhi::InputLayoutCreateDescription mDesc{};
        eastl::fixed_vector<VkVertexInputBindingDescription, rhi::kMaxVertexBindings> mVertexBindingDescriptions{};
        eastl::fixed_vector<VkVertexInputAttributeDescription, rhi::kMaxVertexAttributes> mVertexAttributeDescriptions{};
    };

    class PipelineLayout : public rhi::IPipelineLayout {
    public:
        explicit PipelineLayout( const rhi::PipelineLayoutCreateDescription& desc );

        // Vulkan Specifics
        MKT_NODISCARD operator VkPipelineLayout() const;

        auto SetDebugName(eastl::string_view name) -> void override;

        MKT_NODISCARD auto GetDescription() const -> const rhi::PipelineLayoutCreateDescription& override {
            return mDescription;
        }

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        ~PipelineLayout() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        VkPipelineLayout mPipelineLayout{};

        rhi::PipelineLayoutCreateDescription mDescription{};
    };

    class ShaderTable final : public rhi::IShaderTable {
    public:
        enum class AddressRegion {
            eRayGeneration,
            eRayMiss,
            eHitGroup,
            eCallable,
        };

    public:
        explicit ShaderTable( const rhi::ShaderTableDescription& description );

        MKT_NODISCARD auto GetNumEntries() const -> core::u32 override;
        MKT_NODISCARD auto GetPipeline() const -> rhi::IPipeline* override;
        MKT_NODISCARD auto GetDesc() const -> rhi::ShaderTableDescription const& override;

        MKT_NODISCARD auto GetBuffer() const -> const rhi::BufferHandle&;
        MKT_NODISCARD auto GetRegion( AddressRegion region ) const -> const VkStridedDeviceAddressRegionKHR&;

        ~ShaderTable() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        rhi::ShaderTableDescription mDescription{};
        rhi::RayTracingPipelineHandle mPipeline{};
        rhi::BufferHandle mSbtBuffer{};

        VkStridedDeviceAddressRegionKHR mRayGenRegion{};
        VkStridedDeviceAddressRegionKHR mMissRegion{};
        VkStridedDeviceAddressRegionKHR mHitGroupsRegion{};
        VkStridedDeviceAddressRegionKHR mCallableRegion{};
    };

    class Device final : public rhi::IGpuDevice {
    public:
        explicit Device( const rhi::GpuDeviceCreateInfo& createInfo );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        auto WaitIdle() -> void override;
        auto SavePipelines() -> void override;

        auto UnMap( rhi::IBuffer* buffer ) -> void override;
        
        auto UpdateBindingTable( const rhi::BindingTableDescription& desc, rhi::BindingTableHandle table ) -> void override;

        auto ReleaseDescriptorTableIndex( rhi::DescriptorTableHandle descriptorTable, core::u32 bindingIndex, rhi::DescriptorTableIndex index ) -> void override;

        auto Retire( const rhi::DeviceObject& object ) -> void override;
        auto RunGarbageCollection() -> void override;

        auto SetDebugName( VkObjectType objectType, core::u64 handle, eastl::string_view name ) -> void;

        MKT_NODISCARD auto CreateTexture( const rhi::TextureCreateDescription& description ) -> rhi::TextureHandle override;
        MKT_NODISCARD auto CreateTextureNative( rhi::ObjectType type, rhi::Object object, const rhi::TextureCreateDescription& description ) -> rhi::TextureHandle override;

        MKT_NODISCARD auto CreateBuffer( const rhi::BufferCreateDescription& description ) -> rhi::BufferHandle override;

        // Creates a video buffer through the shared allocator using the supplied codec profile.
        MKT_NODISCARD auto CreateBuffer( const rhi::BufferCreateDescription& description, const VkVideoProfileInfoKHR& profile ) -> rhi::BufferHandle;

        MKT_NODISCARD auto SupportsPlacedResources() const -> bool override;
        MKT_NODISCARD auto CreateMemoryBlock( const rhi::GpuMemoryBlockDescription& description ) -> rhi::GpuMemoryBlockHandle override;
        MKT_NODISCARD auto GetMemoryRequirements( const rhi::TextureCreateDescription& description ) const -> rhi::GpuMemoryRequirements override;
        MKT_NODISCARD auto CreatePlacedTexture( const rhi::TextureCreateDescription& description, rhi::GpuMemoryBlockHandle block, core::usize offset ) -> rhi::TextureHandle override;

        MKT_NODISCARD auto CreateDenoiser( const rhi::DenoiserDescription &description ) -> rhi::DenoiserHandle override;
        MKT_NODISCARD auto CreateSampler( const rhi::SamplerCreateDescription& description ) -> rhi::SamplerHandle override;
        MKT_NODISCARD auto GetDenoiserInputSizes( const rhi::DenoiserDescription &description ) -> rhi::DenoiserInputSizes override;

        MKT_NODISCARD auto CreatePipeline( const rhi::ComputePipelineDescription& description ) -> rhi::PipelineHandle override;
        MKT_NODISCARD auto CreatePipeline( const rhi::GraphicsPipelineDescription& description ) -> rhi::PipelineHandle override;

        MKT_NODISCARD auto CreatePipeline( const rhi::RayTracingPipelineDescription& description ) -> rhi::RayTracingPipelineHandle override;

        MKT_NODISCARD auto AreOpacityMicromapsEnabled() const -> bool;
        MKT_NODISCARD auto CreateShaderTable( const rhi::ShaderTableDescription& description ) -> rhi::ShaderTableHandle override;
        MKT_NODISCARD auto CreateAccelStructure( const rhi::AccelStructureCreateDescription& description ) -> rhi::AccelStructureHandle override;
        MKT_NODISCARD auto GetRayTracingLimits() const -> rhi::RayTracingLimits override;
        /** Whether bottom levels may be made of clusters, which pipelines have to be told. */
        MKT_NODISCARD auto AreClusterStructuresEnabled() const -> bool;
        MKT_NODISCARD auto AreRayTracingTubesEnabled() const -> bool;
        MKT_NODISCARD auto GetClusterProperties() const -> const VkPhysicalDeviceClusterAccelerationStructurePropertiesNV&;
        MKT_NODISCARD auto CreateOpacityMicromap( const rhi::OpacityMicromapCreateDescription& description ) -> rhi::OpacityMicromapHandle override;

        MKT_NODISCARD auto CreateCommandList( rhi::QueueType type ) -> rhi::CommandListHandle override;
        MKT_NODISCARD auto CreateCommandList( const rhi::CommandListCreateDescription& desc ) -> rhi::CommandListHandle override;

        MKT_NODISCARD auto CreateShader( const rhi::ShaderModuleCreateDescription& desc ) -> rhi::ShaderModuleHandle override;

        MKT_NODISCARD auto CreateInputLayout( const rhi::InputLayoutCreateDescription& desc ) -> rhi::InputLayoutHandle override;

        MKT_NODISCARD auto CreateBindingLayout( const rhi::BindingLayoutDescription& desc ) -> rhi::BindingLayoutHandle override;
        MKT_NODISCARD auto CreatePipelineLayout( const rhi::PipelineLayoutCreateDescription& desc ) -> rhi::PipelineLayoutHandle override;
        MKT_NODISCARD auto CreateBindingTable( const rhi::BindingTableDescription& desc, rhi::BindingLayoutHandle layout ) -> rhi::BindingTableHandle override;

        MKT_NODISCARD auto CreateFence( core::u64 fenceInitialValue ) -> rhi::FenceHandle override;

        MKT_NODISCARD auto Map( rhi::IBuffer* buffer ) -> void* override;
        MKT_NODISCARD auto GetCopyAlignment() const -> rhi::CopyAlignment override;
        MKT_NODISCARD auto ReadTextureRegion(
            const rhi::ITexture* texture, const rhi::Rect& region,
            eastl::span<core::u8> destination ) -> bool override;

        // To support bindless techniques in modern graphics APIs
        MKT_NODISCARD auto CreateDescriptorTableLayout( const rhi::DescriptorTableLayoutDescription& desc ) -> rhi::BindingLayoutHandle override;

        MKT_NODISCARD auto CreateDescriptorTable( rhi::BindingLayoutHandle layout ) -> rhi::DescriptorTableHandle override;
        MKT_NODISCARD auto WriteDescriptorTable( rhi::DescriptorTableHandle descriptorTable, const rhi::BindingTableItem& item ) -> rhi::DescriptorTableIndex override;
        auto WriteDescriptorTable( rhi::DescriptorTableHandle descriptorTable, rhi::DescriptorTableIndex index, const rhi::BindingTableItem& item ) -> void override;
        MKT_NODISCARD auto GetDescriptorHeap() -> rhi::DescriptorHeap* override;

        MKT_NODISCARD auto CreateQueryPool( const rhi::QueryPoolDescription& description ) -> rhi::QueryPoolHandle override;
        MKT_NODISCARD auto GetQueryCapabilities( rhi::QueryType type, rhi::QueueType queue ) const -> rhi::QueryCapabilities override;

        MKT_NODISCARD auto CreateVideoDecoder( const rhi::VideoDecoderDescription& description ) -> rhi::VideoDecoderHandle override;
        MKT_NODISCARD auto CreateVideoEncoder( const rhi::VideoEncoderDescription& description ) -> rhi::VideoEncoderHandle override;

        MKT_NODISCARD auto GetQueue( rhi::QueueType type ) -> renderer::rhi::IQueue* override;

        MKT_NODISCARD auto CreateSwapChain( const renderer::rhi::SwapChainDescription& description ) -> rhi::SwapChainHandle override;

        MKT_NODISCARD auto GetMemoryUsage() const -> core::usize override;
        MKT_NODISCARD auto GetMemoryTotal() const -> core::usize override;
        MKT_NODISCARD auto GetMemoryAvailable() const -> core::usize override;
        MKT_NODISCARD auto GetProcessMemoryUsage() const -> rhi::ProcessGpuMemory override;

        MKT_NODISCARD auto IsFeatureSupported( rhi::GpuFeatureSupportFlags supportFlags ) const -> bool override;

        MKT_NODISCARD auto IsFeatureRequested( rhi::GpuFeatureSupportFlags requestFlags ) const -> bool override;

        MKT_NODISCARD auto IsInitialized() const -> bool override;

        MKT_NODISCARD auto SupportsBCTextureCompression() const -> bool override;
        MKT_NODISCARD auto GetGraphicsApi() const -> renderer::rhi::GraphicsAPI override;
        MKT_NODISCARD auto IsGraphicsApi( renderer::rhi::GraphicsAPI api ) const -> bool override;

        MKT_NODISCARD auto GetVendorID() const -> eastl::string_view override;
        MKT_NODISCARD auto GetDeviceName() const -> eastl::string_view override;
        MKT_NODISCARD auto GetDriverVersion() const -> eastl::string_view override;
        MKT_NODISCARD auto GetClocks() const -> rhi::GpuClocks override;
        MKT_NODISCARD auto GetCrashDiagnostics() -> rhi::ICrashDiagnostics& override;

        MKT_NODISCARD auto GetLifetimes() -> rhi::ResourceLifetimes&;
        MKT_NODISCARD auto GetCrashReporter() -> rhi::CrashReporter&;
        MKT_NODISCARD auto GetLifetimeStatistics() const -> rhi::LifetimeStatistics override;

        // VK_NV_device_diagnostic_checkpoints is on.
        MKT_NODISCARD auto HasCheckpoints() const -> bool;

        MKT_NODISCARD auto IsDeviceLost() const noexcept -> bool;

        // Vulkan specifics ================================================
        
        // Native failure observation stays in the backend. This only reports
        // device loss; callers preserve success/timeout/out-of-date/error handling.
        auto ReportDeviceFault( VkResult result, eastl::string_view operation, const std::source_location &location = std::source_location::current() ) noexcept -> void;

        MKT_NODISCARD auto CreateTexture( const ExternalTextureDescription& info ) -> rhi::TextureHandle;
        MKT_NODISCARD auto CreateBinarySemaphore() -> BinarySemaphoreHandle;

        MKT_NODISCARD auto GetInstance() const -> const Instance&;

        MKT_NODISCARD auto GetDummySampler() -> Sampler*;
        MKT_NODISCARD auto GetDummyPipelineLayout() -> PipelineLayout*;
        MKT_NODISCARD auto GetLayoutForEmptySet() -> VkDescriptorSetLayout;

        /** How many descriptors of a kind one bindless table may have. */
        MKT_NODISCARD auto GetBindlessCapacity( rhi::ResourceType type ) const -> core::u32;

        MKT_NODISCARD auto GetUploadManager() -> GpuUploadManager*;
        MKT_NODISCARD auto GetDescriptorAllocator() -> DescriptorAllocatorHandle;

        MKT_NODISCARD auto GetDevice() -> VkDevice;
        MKT_NODISCARD auto SupportsOidn() const -> bool;
        MKT_NODISCARD auto GetDlssContext() -> rhi::DlssContext &;
        MKT_NODISCARD auto GetAllocator() -> GpuMemoryAllocator*;
        MKT_NODISCARD auto GetPhysicalDevice() const -> const PhysicalDevice*;
        MKT_NODISCARD auto GetEnabledExtensions() const -> eastl::span<const eastl::string>;
        MKT_NODISCARD auto GetMaxSceneMultisampling() const -> rhi::Multisampling override;
        MKT_NODISCARD auto SupportsSceneMultisampling( rhi::Multisampling samples ) const -> bool override;

        // Query the physical device features we have enabled ourselves
        MKT_NODISCARD auto GetActivePhysicalDeviceFeatures() const -> const VkPhysicalDeviceFeatures&;
        MKT_NODISCARD auto GetActivePhysicalDeviceFeatures2() const -> const VkPhysicalDeviceFeatures2&;

        // Query the vulkan physical device features we have enabled ourselves
        MKT_NODISCARD auto GetActive11Features() const -> const VkPhysicalDeviceVulkan11Features&;
        MKT_NODISCARD auto GetActive12Features() const -> const VkPhysicalDeviceVulkan12Features&;
        MKT_NODISCARD auto GetActive13Features() const -> const VkPhysicalDeviceVulkan13Features&;

        ~Device() override = default;

    private:
        // [Internal constants]
        static constexpr core::u32 kVersionMajor{ 1 };
        static constexpr core::u32 kVersionMinor{ 3 };
        static constexpr core::u32 kVersionPatch{ 0 };

        static constexpr core::u32 kMaxQueuesPerFamily{ 4 };
        static constexpr core::f32 kQueueDefaultPriority{ 1.0f };

    private:
        // [Internal usage]
        auto InitInstance() -> void;
        auto InitLogicalDevice() -> void;

        /** What the enabled extensions for clusters and partitions allow. */
        auto QueryRayTracingLimits() -> void;
        auto InitLogicalQueues() -> void;
        auto InitPipelineCache() -> void;
        auto InitMemoryAllocator() -> void;
        auto InitDescriptorAllocator() -> void;

        auto InitDummyResources() -> void;
        auto DestroyDummyResources() -> void;

        auto CollectCrash( eastl::string_view stem, rhi::CrashLog::ReportInfo& info ) -> void;

        MKT_NODISCARD auto IsDeviceSuitable( const PhysicalDevice& device ) -> bool;

    private:
        eastl::string mVendorID{};
        eastl::string mDeviceName{};
        eastl::string mDriverVersion{};
        rhi::AdapterClocks mClocks{};

        rhi::GraphicsAPI mApi{};
        rhi::ValidationLevel mValidation{ rhi::ValidationLevel::eOff };
        core::u32 mFramesInFlight{};
        bool mGeneralTextureLayout{};
        bool mIsInitialized{ false };

        // OpenGL convention
        rhi::ViewportConvention mViewportConvention{ renderer::rhi::ViewportConvention::eRightHanded_OriginBottomLeft };
        rhi::GpuDeviceType mDeviceType{ renderer::rhi::GpuDeviceType::eInvalid };

        // Requests constrain selection; support describes the selected GPU independently.
        rhi::GpuFeatureSupportFlags mRequestedFeatures{ rhi::GpuFeatureSupportFlagsBits::None };
        rhi::GpuFeatureSupportFlags mOptionalFeatures{ rhi::GpuFeatureSupportFlagsBits::None };
        rhi::GpuFeatureSupportFlags mSupportedFeatures{ rhi::GpuFeatureSupportFlagsBits::None };

        // One queue per family index
        ankerl::unordered_dense::map<rhi::QueueType, core::Ref<Queue>> mQueues{};

        // Owns the physical devices too.
        eastl::unique_ptr<Instance> mInstance{};
        VkDevice mLogicalDevice{};
        PhysicalDevice* mPhysicalDevice{};

        eastl::unique_ptr<rhi::IGpuAllocator> mGpuAllocator{};
        eastl::unique_ptr<GpuUploadManager> mUploadManager{};
        rhi::ResourceLifetimes mLifetimes{};
        rhi::DescriptorHeap mDescriptorHeap{ *this };

        VkPipelineCache mPipelineCache{};
        filesystem::Path mPipelineCachePath{};
        core::usize mStoredPipelineBytes{};// how much the file holds

        rhi::SamplerHandle mDummySampler{};
        rhi::PipelineLayoutHandle mEmptyPipelineLayout{};
        rhi::BindingLayoutHandle mEmptyBindingLayout{};

        eastl::unique_ptr<IDescriptorAllocatorPool> mDescriptorAllocatorPool{};

        eastl::vector<eastl::string> mExtensions{};

        bool mOidnSupported{};
        bool mDlssExtensionsReady{};
        rhi::DlssContext mDlssContext{};
        rhi::CrashReporter mCrashReporter;

        VkPhysicalDeviceFeatures mEnabledFeatures{};
        VkPhysicalDeviceFeatures2 mEnabledFeatures2{};
        VkPhysicalDeviceVulkan11Features mEnabled11Features{};
        VkPhysicalDeviceVulkan12Features mEnabled12Features{};
        VkPhysicalDeviceVulkan13Features mEnabled13Features{};

        core::u32 mMaximumPartitions{};
        VkPhysicalDeviceClusterAccelerationStructurePropertiesNV mClusterProperties{ initializers::PhysicalDeviceClusterAccelerationStructurePropertiesNV() };

        bool mFaultBinaryEnabled{};
        bool mCheckpointsEnabled{};
        bool mVideoEncodingEnabled{};
        bool mOpacityMicromapsEnabled{};// VK_EXT_opacity_micromap was enabled ( InitLogicalDevice ).

    };
}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_DEVICE_HH
