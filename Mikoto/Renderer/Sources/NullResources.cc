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


#include <EASTL/utility.h>

#include <Renderer/Rhi/Null/NullResources.hh>

namespace mikoto::renderer::null {

    Texture::Texture( const TextureCreateDescription &description )
        : mDescription{ description } {
        // The pixels have nowhere to go.
        mDescription.mInitialData = {};
        mResourceType = description.mResourceType;
        mHeapType = description.mHeapType;
    }

    auto Texture::Initialize() -> void {
        mIsAllocated = true;
    }

    auto Texture::Destroy() -> void {
        mIsAllocated = false;
    }

    auto Texture::GetInitialLayout() const -> TextureLayoutFlags {
        return mDescription.mInitialLayout;
    }

    auto Texture::GetFormat() const -> Format {
        return mDescription.mFormat;
    }

    auto Texture::GetWidth() const -> core::u32 {
        return mDescription.mWidth;
    }

    auto Texture::GetHeight() const -> core::u32 {
        return mDescription.mHeight;
    }

    auto Texture::GetDepth() const -> core::u32 {
        return mDescription.mDepth;
    }

    auto Texture::GetTextureUsage() const -> TextureUsageFlags {
        return mDescription.mUsage;
    }

    auto Texture::GetDimension() const -> TextureDimension {
        return mDescription.mDimension;
    }

    auto Texture::GetSampleCount() const -> Multisampling {
        return mDescription.mMultisampling;
    }

    auto Texture::GetMipLevelCount() const -> core::u32 {
        return mDescription.mMipCount;
    }

    auto Texture::GetStorageSizeBytes() const -> core::usize {
        return 0;
    }

    Buffer::Buffer( const BufferCreateDescription &description )
        : mDescription{ description } {
        mDescription.mSpanHandle.Reset();
        mResourceType = description.mResourceType;
        mHeapType = description.mHeapType;
        mCpuAccess = description.mCpuAccess;
    }

    auto Buffer::Map() -> void * {
        mBytes.resize( GetSizeBytes() );
        return mBytes.data();
    }

    auto Buffer::Initialize() -> void {
        mIsAllocated = true;
    }

    auto Buffer::Destroy() -> void {
        mIsAllocated = false;
    }

    auto Buffer::GetGpuDeviceAddress() -> DeviceAddress {
        return kNullDeviceAddress;
    }

    auto Buffer::GetShaderDeviceAddress() -> DeviceAddress {
        return kNullDeviceAddress;
    }

    auto Buffer::GetUsage() const -> BufferUsageFlags {
        return mDescription.mUsageFlags;
    }

    auto Buffer::GetDataType() const -> BufferDataType {
        return mDescription.mDataType;
    }

    auto Buffer::GetData() const -> memory::BufferSpanHandle {
        return {};
    }

    auto Buffer::GetSizeBytes() const -> core::usize {
        return mDescription.mElementCount * mDescription.mElementSize;
    }

    auto Buffer::GetFormat() const -> Format {
        return mDescription.mFormat;
    }

    auto Buffer::GetCount() const -> core::usize {
        return mDescription.mElementCount;
    }

    Sampler::Sampler( const SamplerCreateDescription &description )
        : mDescription{ description } {
    }

    auto Sampler::Initialize() -> void {
        mIsAllocated = true;
    }

    auto Sampler::Destroy() -> void {
        mIsAllocated = false;
    }

    auto Sampler::GetMinFilter() const -> SamplerFilter {
        return mDescription.mMinFilter;
    }

    auto Sampler::GetMagFilter() const -> SamplerFilter {
        return mDescription.mMagFilter;
    }

    auto Sampler::GetWrapU() const -> SamplerWrapMode {
        return mDescription.mWrapU;
    }

    auto Sampler::GetWrapV() const -> SamplerWrapMode {
        return mDescription.mWrapV;
    }

    auto Sampler::GetWrapW() const -> SamplerWrapMode {
        return mDescription.mWrapW;
    }

    auto Sampler::GetMipLevels() const -> float {
        return mDescription.mMipLevels;
    }

    Fence::Fence( const core::u64 value )
        : mValue{ value } {
    }

    auto Fence::Initialize() -> void {
        mIsAllocated = true;
    }

    auto Fence::Destroy() -> void {
        mIsAllocated = false;
    }

    auto Fence::GetCompletionValue() const -> core::u64 {
        return mValue.load();
    }

    auto Fence::Signal( core::u64 fenceValue ) -> bool {
        mValue.store( fenceValue );
        return true;
    }

    auto Fence::Wait( core::u64, core::u64 ) -> bool {
        // Whoever signals has done so when submitting: nothing is ever on its way.
        return true;
    }

    CommandList::CommandList( const QueueType queue )
        : mQueue{ queue } {
    }

    auto CommandList::Initialize() -> void {
        mIsAllocated = true;
    }

    auto CommandList::Destroy() -> void {
        mIsAllocated = false;
    }

    auto CommandList::DecodeVideo( const VideoDecodeDescription& ) -> void {
    }

    auto CommandList::WriteVideoPicture( IVideoSurface*, ITexture*, ITexture* ) -> void {
    }

    auto CommandList::EncodeVideo( const VideoEncodeDescription& ) -> void {
    }

    auto CommandList::ReadVideoPicture( IVideoEncoder*, core::u32 ) -> void {
    }

    auto CommandList::Open( const CommandListBeginDescription& ) -> void {
    }

    auto CommandList::Close() -> void {
    }

    auto CommandList::ReleaseCompletedResources() -> void {
    }

    auto CommandList::SetBarrier( const BarrierDescription& ) -> void {
    }

    auto CommandList::SetClearColor( ITexture*, Color ) -> void {
    }

    auto CommandList::Write( IBuffer*, ITexture* ) -> void {
    }

    auto CommandList::Write( ITexture*, const void*, core::usize ) -> void {
    }

    auto CommandList::Copy( ITexture*, const TextureSlice&, ITexture*, const TextureSlice& ) -> void {
    }

    auto CommandList::Resolve( ITexture*, const TextureSlice&, ITexture*, const TextureSlice& ) -> void {
    }

    auto CommandList::Write( IBuffer*, const void*, core::usize ) -> void {
    }

    auto CommandList::Write( IBuffer*, core::usize, const void*, core::usize ) -> void {
    }

    auto CommandList::Copy( IBuffer*, IBuffer* ) -> void {
    }

    auto CommandList::Copy( IBuffer*, IBuffer*, core::usize ) -> void {
    }

    auto CommandList::Copy( IBuffer*, ITexture* ) -> void {
    }

    auto CommandList::Copy( IBuffer*, ITexture*, const TextureSlice& ) -> void {
    }

    auto CommandList::BeginRenderPass( RenderPassDescription& ) -> void {
    }

    auto CommandList::EndRenderPass() -> void {
    }

    auto CommandList::BindPipeline( IPipeline* ) -> void {
    }

    auto CommandList::SetViewportState( const ViewportState& ) -> void {
    }

    auto CommandList::SetViewport( eastl::span<const Viewport> ) -> void {
    }

    auto CommandList::SetScissors( eastl::span<const Rect> ) -> void {
    }

    auto CommandList::SetPolygonLineWidth( core::f32 ) -> void {
    }

    auto CommandList::BindIndexBuffer( IBuffer* ) -> void {
    }

    auto CommandList::BindIndirectBuffer( IBuffer* ) -> void {
    }

    auto CommandList::BindVertexBuffer( const VertexBufferBinding& ) -> void {
    }

    auto CommandList::BindVertexBuffers( eastl::span<const VertexBufferBinding> ) -> void {
    }

    auto CommandList::BindPipelineResources( const BindResourcesDescription& ) -> void {
    }

    auto CommandList::Draw( const DrawArguments& ) -> void {
    }

    auto CommandList::DrawIndexed( const DrawArguments& ) -> void {
    }

    auto CommandList::DrawIndirect( core::u32, core::u32 ) -> void {
    }

    auto CommandList::DrawIndexedIndirect( core::u32, core::u32 ) -> void {
    }

    auto CommandList::DrawIndexedIndirectCount( IBuffer *, core::u32, core::u32, core::u32 ) -> void {
    }

    auto CommandList::DispatchMesh( core::u32, core::u32, core::u32 ) -> void {
    }

    auto CommandList::DispatchMeshIndirect( IBuffer *, core::u32 ) -> void {
    }

    auto CommandList::Dispatch( core::u32, core::u32, core::u32 ) -> void {
    }

    auto CommandList::DispatchIndirect( IBuffer *, core::u32 ) -> void {
    }

    auto CommandList::DispatchRays( const RayTracingDispatchDescription& ) -> void {
    }

    auto CommandList::BindShaderTable( IShaderTable* ) -> void {
    }

    auto CommandList::SetPushConstants( IPipelineLayout*, const void*, core::usize, ShaderFlags ) -> void {
    }

    auto CommandList::BeginDebugLabel( eastl::string_view, Color ) -> void {
    }

    auto CommandList::EndDebugLabel() -> void {
    }

    auto CommandList::CollectGpuProfile() -> void {
    }

    auto CommandList::BeginGpuProfileZone( eastl::string_view, std::source_location ) -> void {
    }

    auto CommandList::EndGpuProfileZone() -> void {
    }

    auto CommandList::BeginQuery( IQueryPool*, core::u32 ) -> void {
    }

    auto CommandList::EndQuery( IQueryPool*, core::u32 ) -> void {
    }

    auto CommandList::WriteTimestamp( IQueryPool*, core::u32 ) -> void {
    }

    auto CommandList::Build( eastl::span<const AccelStructureBuild> ) -> void {
    }

    auto CommandList::WriteCompactedSizes( eastl::span<IAccelerationStructure* const>, IQueryPool*, core::u32 ) -> void {
    }

    auto CommandList::Compact( IAccelerationStructure*, IAccelerationStructure* ) -> void {
    }

    auto CommandList::MeasureClusters( eastl::span<const ClusterGeometry>, IBuffer* ) -> void {
    }

    auto CommandList::BuildClusters( eastl::span<const ClusterGeometry> ) -> void {
    }

    auto CommandList::WriteInstances( IAccelerationStructure*, eastl::span<const PartitionedInstance> ) -> void {
    }

    auto CommandList::AcquireResource( const BufferBarrierDescription&, IQueue* ) -> void {
    }

    auto CommandList::ReleaseResource( const BufferBarrierDescription&, IQueue* ) -> void {
    }

    auto CommandList::AcquireResource( const TextureBarrierDescription&, IQueue* ) -> void {
    }

    auto CommandList::ReleaseResource( const TextureBarrierDescription&, IQueue* ) -> void {
    }

    auto CommandList::GetStatistics() const -> const CommandListStatistics& {
        return mStatistics;
    }

    auto CommandList::GetResourceUsage( const DeviceObject* ) const -> eastl::optional<ResourceUsage> {
        return eastl::nullopt;
    }

    auto CommandList::GetTextureUsage( const ITexture*, const TextureSubresourceSet& ) const -> eastl::optional<ResourceUsage> {
        return eastl::nullopt;
    }

    auto CommandList::InitializeDenoiser( DenoiserBase * ) -> bool {
        return false;
    }

    auto CommandList::DispatchDenoiser( DenoiserBase *, const DenoiserDispatch & ) -> DenoiserResult {
        return DenoiserResult::eUnavailable;
    }

    auto CommandList::GetQueueType() const -> QueueType {
        return mQueue;
    }

    Queue::Queue( const QueueType type )
        : mType{ type } {
    }

    auto Queue::Initialize() -> void {
        mIsAllocated = true;
    }

    auto Queue::Destroy() -> void {
        mIsAllocated = false;
    }

    auto Queue::ExecuteCommandLists( const SubmitInfo& submitInfo ) -> void {
        for ( auto [value, fence]: submitInfo.mSignals ) {
            ( void )fence->Signal( value );
        }
    }

    auto Queue::GetType() const -> QueueType {
        return mType;
    }

    auto Queue::GetOpSupportFlags() const -> QueueOpSupportFlags {
        return {};
    }

    auto Queue::GetPendingSubmissionCount() const -> core::usize {
        return 0;
    }

    auto Queue::GetTimestampCalibration() const -> TimestampCalibration {
        return {};
    }

}// namespace mikoto::renderer::null
