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


#include <Rhi/Null/NullDevice.hh>
#include <Rhi/Null/NullResources.hh>

namespace mikoto::rhi::null {

    ContextProvider::ContextProvider( const ContextProviderCreateInfo& createInfo )
        : mApi{ createInfo.mApi } {
    }

    auto ContextProvider::Initialize() -> void {
    }

    auto ContextProvider::Shutdown() -> void {
    }

    auto ContextProvider::CreateDevice( const GpuDeviceCreateInfo& ) -> eastl::unique_ptr<IGpuDevice> {
        return eastl::make_unique<Device>( *this );
    }

    auto ContextProvider::GetGraphicsApi() const -> GraphicsAPI {
        return mApi;
    }

    auto ContextProvider::GetValidationLevel() const -> ValidationLevel {
        return ValidationLevel::eOff;
    }

    auto ContextProvider::GetCrashDiagnosticsLevel() const -> CrashDiagnosticsLevel {
        return CrashDiagnosticsLevel::eOff;
    }

    Device::Device( const ContextProvider& provider )
        : mCrashReporter{ provider.GetGraphicsApi(), provider.GetCrashDiagnosticsLevel() } {
    }

    auto Device::Initialize() -> void {
        mQueue = core::Ref<Queue>::New( QueueType::eGraphics );
        mQueue->Initialize( this );
        mIsInitialized = true;
    }

    auto Device::Shutdown() -> void {
        mQueue.Reset();
        mIsInitialized = false;
    }

    auto Device::UnMap( IBuffer* ) -> void {
    }

    auto Device::UpdateBindingTable( const BindingTableDescription&, BindingTableHandle ) -> void {
    }

    auto Device::ReleaseDescriptorTableIndex( DescriptorTableHandle, core::u32, DescriptorTableIndex ) -> void {
    }

    auto Device::RunGarbageCollection() -> void {
    }

    auto Device::SavePipelines() -> void {
    }

    auto Device::WaitIdle() -> void {
    }

    auto Device::CreateDenoiser( const DenoiserDescription & ) -> DenoiserHandle {
        return {};
    }

    auto Device::GetDenoiserInputSizes( const DenoiserDescription & ) -> DenoiserInputSizes {
        return {};
    }

    auto Device::CreateVideoDecoder( const VideoDecoderDescription& ) -> VideoDecoderHandle {
        return {};
    }

    auto Device::CreateVideoEncoder( const VideoEncoderDescription& ) -> VideoEncoderHandle {
        return {};
    }

    auto Device::CreateTexture( const TextureCreateDescription& description ) -> TextureHandle {
        auto resource{ core::Ref<Texture>::New( description ) };
        resource->Initialize( this );
        return resource;
    }

    auto Device::CreateTextureNative( ObjectType, Object, const TextureCreateDescription& ) -> TextureHandle {
        return {};
    }

    auto Device::CreateBuffer( const BufferCreateDescription& description ) -> BufferHandle {
        auto resource{ core::Ref<Buffer>::New( description ) };
        resource->Initialize( this );
        return resource;
    }

    auto Device::CreateMemoryBlock( const GpuMemoryBlockDescription& ) -> GpuMemoryBlockHandle {
        return {};
    }

    auto Device::CreatePlacedTexture( const TextureCreateDescription& description, GpuMemoryBlockHandle block, core::usize offset ) -> TextureHandle {
        return CreateTexture( description );
    }

    auto Device::SupportsPlacedResources() const -> bool {
        return false;
    }

    auto Device::GetMemoryRequirements( const TextureCreateDescription& ) const -> GpuMemoryRequirements {
        return {};
    }

    auto Device::CreateSampler( const SamplerCreateDescription& description ) -> SamplerHandle {
        auto resource{ core::Ref<Sampler>::New( description ) };
        resource->Initialize( this );
        return resource;
    }

    auto Device::CreatePipeline( const ComputePipelineDescription& ) -> PipelineHandle {
        return {};
    }

    auto Device::CreatePipeline( const GraphicsPipelineDescription& ) -> PipelineHandle {
        return {};
    }

    auto Device::IsFeatureSupported( GpuFeatureSupportFlags ) const -> bool {
        return false;
    }

    auto Device::IsFeatureRequested( GpuFeatureSupportFlags ) const -> bool {
        return false;
    }

    auto Device::SupportsBCTextureCompression() const -> bool {
        return true;
    }

    auto Device::SupportsASTCTextureCompression() const -> bool {
        return true;
    }

    auto Device::CreatePipeline( const RayTracingPipelineDescription& ) -> RayTracingPipelineHandle {
        return {};
    }

    auto Device::CreateAccelStructure( const AccelStructureCreateDescription& ) -> AccelStructureHandle {
        return {};
    }

    auto Device::GetRayTracingLimits() const -> RayTracingLimits {
        return {};
    }

    auto Device::CreateOpacityMicromap( const OpacityMicromapCreateDescription& ) -> OpacityMicromapHandle {
        return {};
    }

    auto Device::CreateCommandList( QueueType queue ) -> CommandListHandle {
        auto resource{ core::Ref<CommandList>::New( queue ) };
        resource->Initialize( this );
        return resource;
    }

    auto Device::CreateCommandList( const CommandListCreateDescription& desc ) -> CommandListHandle {
        auto resource{ CreateCommandList( desc.mQueueType ) };
        resource->SetDebugName( desc.mName );
        return resource;
    }

    auto Device::CreateShader( const ShaderModuleCreateDescription& ) -> ShaderModuleHandle {
        return {};
    }

    auto Device::CreateShaderTable( const ShaderTableDescription& ) -> ShaderTableHandle {
        return {};
    }

    auto Device::CreateInputLayout( const InputLayoutCreateDescription& ) -> InputLayoutHandle {
        return {};
    }

    auto Device::CreateFence( core::u64 fenceInitialValue ) -> FenceHandle {
        auto resource{ core::Ref<Fence>::New( fenceInitialValue ) };
        resource->Initialize( this );
        return resource;
    }

    auto Device::Map( IBuffer* buffer ) -> void* {
        return core::checked_cast<Buffer *>( buffer )->Map();
    }

    auto Device::GetCopyAlignment() const -> CopyAlignment {
        return {};
    }

    auto Device::ReadTextureRegion( const ITexture*, const Rect&, eastl::span<core::u8> ) -> bool {
        return false;
    }

    auto Device::CreateBindingLayout( const BindingLayoutDescription& ) -> BindingLayoutHandle {
        return {};
    }

    auto Device::CreatePipelineLayout( const PipelineLayoutCreateDescription& ) -> PipelineLayoutHandle {
        return {};
    }

    auto Device::CreateBindingTable( const BindingTableDescription&, BindingLayoutHandle ) -> BindingTableHandle {
        return {};
    }

    auto Device::CreateDescriptorTableLayout( const DescriptorTableLayoutDescription& ) -> BindingLayoutHandle {
        return {};
    }

    auto Device::CreateDescriptorTable( BindingLayoutHandle ) -> DescriptorTableHandle {
        return {};
    }

    auto Device::WriteDescriptorTable( DescriptorTableHandle, const BindingTableItem& ) -> DescriptorTableIndex {
        return {};
    }

    auto Device::WriteDescriptorTable( DescriptorTableHandle, DescriptorTableIndex, const BindingTableItem& ) -> void {
    }

    auto Device::GetDescriptorHeap() -> DescriptorHeap* {
        return nullptr;
    }

    auto Device::CreateSwapChain( const SwapChainDescription& ) -> SwapChainHandle {
        return {};
    }

    auto Device::CreateQueryPool( const QueryPoolDescription& ) -> QueryPoolHandle {
        return {};
    }

    auto Device::GetQueryCapabilities( QueryType, QueueType ) const -> QueryCapabilities {
        return {};
    }

    auto Device::GetQueue( QueueType type ) -> IQueue* {
        return type == QueueType::eGraphics ? mQueue.GetPtr() : nullptr;
    }

    auto Device::SupportsSceneMultisampling( Multisampling samples ) const -> bool {
        return samples == Multisampling::eMsaaX1;
    }

    auto Device::GetMaxSceneMultisampling() const -> Multisampling {
        return Multisampling::eMsaaX1;
    }

    auto Device::GetMemoryUsage() const -> core::usize {
        return 0;
    }

    auto Device::GetProcessMemoryUsage() const -> ProcessGpuMemory {
        return {};
    }

    auto Device::GetMemoryTotal() const -> core::usize {
        return 0;
    }

    auto Device::GetMemoryAvailable() const -> core::usize {
        return 0;
    }

    auto Device::IsInitialized() const -> bool {
        return mIsInitialized;
    }

    auto Device::IsGraphicsApi( GraphicsAPI api ) const -> bool {
        return api == GraphicsAPI::eNull;
    }

    auto Device::GetGraphicsApi() const -> GraphicsAPI {
        return GraphicsAPI::eNull;
    }

    auto Device::GetDeviceName() const -> eastl::string_view {
        return "None";
    }

    auto Device::GetVendorID() const -> eastl::string_view {
        return {};
    }

    auto Device::GetDriverVersion() const -> eastl::string_view {
        return {};
    }

    auto Device::GetClocks() const -> GpuClocks {
        return {};
    }

    auto Device::GetLifetimes() -> ResourceLifetimes * {
        return nullptr;
    }

    auto Device::GetCrashDiagnostics() -> ICrashDiagnostics& {
        return mCrashReporter;
    }

}// namespace mikoto::rhi::null
