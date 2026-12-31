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

#ifndef MIKOTO_RENDERER_RHI_NULL_NULL_RESOURCES_HH
#define MIKOTO_RENDERER_RHI_NULL_NULL_RESOURCES_HH

#include <EASTL/atomic.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/CommandQueue.hh>
#include <Renderer/Rhi/Fence.hh>
#include <Renderer/Rhi/QueryPool.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::renderer::null {

    // What the code that loads a game asks a device for, without anything behind it.
    using namespace rhi;

    /** Knows what it would have been. */
    class Texture final : public ITexture {
    public:
        using DeviceObject::Initialize;

        explicit Texture( const TextureCreateDescription &description );

        MKT_NODISCARD auto GetInitialLayout() const -> TextureLayoutFlags override;
        MKT_NODISCARD auto GetFormat() const -> Format override;
        MKT_NODISCARD auto GetWidth() const -> core::u32 override;
        MKT_NODISCARD auto GetHeight() const -> core::u32 override;
        MKT_NODISCARD auto GetDepth() const -> core::u32 override;
        MKT_NODISCARD auto GetTextureUsage() const -> TextureUsageFlags override;
        MKT_NODISCARD auto GetDimension() const -> TextureDimension override;
        MKT_NODISCARD auto GetSampleCount() const -> Multisampling override;
        MKT_NODISCARD auto GetMipLevelCount() const -> core::u32 override;
        MKT_NODISCARD auto GetStorageSizeBytes() const -> core::usize override;

    protected:
        auto Initialize() -> void override;
        auto Destroy() -> void override;

    private:
        TextureCreateDescription mDescription{};
    };

    /** Has memory once somebody maps it. */
    class Buffer final : public IBuffer {
    public:
        using DeviceObject::Initialize;

        explicit Buffer( const BufferCreateDescription &description );

        MKT_NODISCARD auto Map() -> void *;

        MKT_NODISCARD auto GetGpuDeviceAddress() -> DeviceAddress override;
        MKT_NODISCARD auto GetShaderDeviceAddress() -> DeviceAddress override;
        MKT_NODISCARD auto GetUsage() const -> BufferUsageFlags override;
        MKT_NODISCARD auto GetDataType() const -> BufferDataType override;
        MKT_NODISCARD auto GetSizeBytes() const -> core::usize override;
        MKT_NODISCARD auto GetFormat() const -> Format override;
        MKT_NODISCARD auto GetCount() const -> core::usize override;

    protected:
        auto Initialize() -> void override;
        auto Destroy() -> void override;

    private:
        BufferCreateDescription mDescription{};
        eastl::vector<core::ubyte> mBytes{};
    };

    class Sampler final : public ISampler {
    public:
        using DeviceObject::Initialize;

        explicit Sampler( const SamplerCreateDescription &description );

        MKT_NODISCARD auto GetMinFilter() const -> SamplerFilter override;
        MKT_NODISCARD auto GetMagFilter() const -> SamplerFilter override;
        MKT_NODISCARD auto GetWrapU() const -> SamplerWrapMode override;
        MKT_NODISCARD auto GetWrapV() const -> SamplerWrapMode override;
        MKT_NODISCARD auto GetWrapW() const -> SamplerWrapMode override;
        MKT_NODISCARD auto GetMipLevels() const -> float override;

    protected:
        auto Initialize() -> void override;
        auto Destroy() -> void override;

    private:
        SamplerCreateDescription mDescription{};
    };

    /** Counts on the CPU. */
    class Fence final : public IFence {
    public:
        using DeviceObject::Initialize;

        explicit Fence( core::u64 value );

        MKT_NODISCARD auto GetCompletionValue() const -> core::u64 override;
        MKT_NODISCARD auto Signal( core::u64 fenceValue ) -> bool override;
        MKT_NODISCARD auto Wait( core::u64 fenceValue, core::u64 timeoutMs ) -> bool override;

    protected:
        auto Initialize() -> void override;
        auto Destroy() -> void override;

    private:
        eastl::atomic<core::u64> mValue{};
    };

    /** Records nothing. */
    class CommandList final : public ICommandList {
    public:
        using DeviceObject::Initialize;

        explicit CommandList( QueueType queue );

        auto DecodeVideo( const VideoDecodeDescription& description ) -> void override;
        auto WriteVideoPicture( IVideoSurface* picture, ITexture* luma, ITexture* chroma ) -> void override;
        
        auto EncodeVideo( const VideoEncodeDescription& description ) -> void override;
        auto ReadVideoPicture( IVideoEncoder* encoder, core::u32 slot ) -> void override;
        
        auto Close() -> void override;
        auto Open( const CommandListBeginDescription& desc ) -> void override;
        
        auto ReleaseCompletedResources() -> void override;
        
        auto SetBarrier( const BarrierDescription& description ) -> void override;
        auto SetClearColor( ITexture* renderTarget, Color color ) -> void override;
        
        auto Copy( IBuffer* src, ITexture* dest, eastl::span<const BufferTextureRegion> regions ) -> void override;
        
        auto Write( ITexture* target, const void* data, core::usize byteSize ) -> void override;
        
        auto Copy( ITexture* src, const TextureSlice& srcSlice, ITexture* dest, const TextureSlice& destSlice ) -> void override;
        
        auto Resolve( ITexture* src, const TextureSlice& srcSlice, ITexture* dest, const TextureSlice& destSlice ) -> void override;
        
        auto Write( IBuffer* target, const void* data, core::usize byteSize ) -> void override;
        auto Write( IBuffer* target, core::usize destOffset, const void* data, core::usize byteSize ) -> void override;
        
        auto Copy( IBuffer* src, IBuffer* dest ) -> void override;
        auto Copy( IBuffer* src, core::usize srcOffset, IBuffer* dest, core::usize destOffset, core::usize byteSize ) -> void override;
        auto Copy( IBuffer* dest, ITexture* src ) -> void override;
        auto Copy( IBuffer* dest, ITexture* src, const TextureSlice& srcSlice ) -> void override;
        
        auto EndRenderPass() -> void override;
        auto BeginRenderPass( RenderPassDescription& state ) -> void override;
        
        auto BindPipeline( IPipeline* pipeline ) -> void override;
        
        auto SetViewportState( const ViewportState& vs ) -> void override;
        
        auto SetViewport( eastl::span<const Viewport> viewports ) -> void override;
        auto SetScissors( eastl::span<const Rect> scissorRects ) -> void override;
        
        auto SetPolygonLineWidth( core::f32 width ) -> void override;
        
        auto BindIndexBuffer( IBuffer* buffer ) -> void override;
        
        auto BindIndirectBuffer( IBuffer* buffer ) -> void override;
        auto BindVertexBuffer( const VertexBufferBinding& binding ) -> void override;
        auto BindVertexBuffers( eastl::span<const VertexBufferBinding> binding ) -> void override;
        
        auto BindPipelineResources( const BindResourcesDescription& desc ) -> void override;
        
        auto Draw( const DrawArguments& args ) -> void override;
        auto DrawIndexed( const DrawArguments& args ) -> void override;
        auto DrawIndirect( core::u32 offset, core::u32 drawCount ) -> void override;
        
        auto DrawIndexedIndirect( core::u32 offset, core::u32 drawCount ) -> void override;
        auto DrawIndexedIndirectCount( IBuffer * countBuffer, core::u32 offset, core::u32 countOffset, core::u32 maxDrawCount ) -> void override;
        
        auto DispatchMesh( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void override;
        auto DispatchMeshIndirect( IBuffer * arguments, core::u32 offset ) -> void override;
        
        auto Dispatch( core::u32 groupsX, core::u32 groupsY, core::u32 groupsZ ) -> void override;
        auto DispatchIndirect( IBuffer * arguments, core::u32 offset ) -> void override;
        
        auto DispatchRays( const RayTracingDispatchDescription& desc ) -> void override;
        
        auto BindShaderTable( IShaderTable* table ) -> void override;
        
        auto SetPushConstants( IPipelineLayout* pipelineLayout, const void* data, core::usize byteSize, ShaderFlags stageVisibility ) -> void override;
        
        auto EndDebugLabel() -> void override;
        auto BeginDebugLabel( eastl::string_view name, Color color ) -> void override;
        
        auto CollectGpuProfile() -> void override;
        auto BeginGpuProfileZone( eastl::string_view name, std::source_location source ) -> void override;
        auto EndGpuProfileZone() -> void override;
        auto BeginQuery( IQueryPool* pool, core::u32 index ) -> void override;
        auto EndQuery( IQueryPool* pool, core::u32 index ) -> void override;
        auto WriteTimestamp( IQueryPool* pool, core::u32 index ) -> void override;
        auto Build( eastl::span<const AccelStructureBuild> builds ) -> void override;
        
        auto WriteCompactedSizes( eastl::span<IAccelerationStructure* const> structures, IQueryPool* pool, core::u32 first ) -> void override;
        
        auto Compact( IAccelerationStructure* source, IAccelerationStructure* destination ) -> void override;
        
        auto MeasureClusters( eastl::span<const ClusterGeometry> clusters, IBuffer* sizes ) -> void override;
        
        auto BuildClusters( eastl::span<const ClusterGeometry> clusters ) -> void override;
        auto WriteInstances( IAccelerationStructure* scene, eastl::span<const PartitionedInstance> instances ) -> void override;

        auto AcquireResource( const BufferBarrierDescription& description, IQueue* sourceQueue ) -> void override;
        
        auto ReleaseResource( const BufferBarrierDescription& description, IQueue* destQueue ) -> void override;
        auto AcquireResource( const TextureBarrierDescription& description, IQueue* sourceQueue ) -> void override;
        auto ReleaseResource( const TextureBarrierDescription& description, IQueue* destQueue ) -> void override;

        MKT_NODISCARD auto GetStatistics() const -> const CommandListStatistics& override;
        MKT_NODISCARD auto GetResourceUsage( const DeviceObject* resource ) const -> eastl::optional<ResourceUsage> override;
        MKT_NODISCARD auto GetTextureUsage( const ITexture* texture, const TextureSubresourceSet& range ) const -> eastl::optional<ResourceUsage> override;
        MKT_NODISCARD auto InitializeDenoiser( DenoiserBase * denoiser ) -> bool override;
        MKT_NODISCARD auto DispatchDenoiser( DenoiserBase * denoiser, const DenoiserDispatch & dispatch ) -> DenoiserResult override;
        MKT_NODISCARD auto GetQueueType() const -> QueueType override;

    protected:
        auto Initialize() -> void override;
        auto Destroy() -> void override;

    private:
        QueueType mQueue{ QueueType::eInvalid };
        CommandListStatistics mStatistics{};
    };

    /** Is done with everything at once. */
    class Queue final : public IQueue {
    public:
        using DeviceObject::Initialize;

        explicit Queue( QueueType type );

        auto ExecuteCommandLists( const SubmitInfo& submitInfo ) -> void override;
        MKT_NODISCARD auto GetType() const -> QueueType override;
        MKT_NODISCARD auto GetOpSupportFlags() const -> QueueOpSupportFlags override;
        MKT_NODISCARD auto GetPendingSubmissionCount() const -> core::usize override;
        MKT_NODISCARD auto GetTimestampCalibration() const -> TimestampCalibration override;

    protected:
        auto Initialize() -> void override;
        auto Destroy() -> void override;

    private:
        QueueType mType{ QueueType::eInvalid };
    };
}// namespace mikoto::renderer::null

#endif// MIKOTO_RENDERER_RHI_NULL_NULL_RESOURCES_HH
