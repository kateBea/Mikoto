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


#ifndef MIKOTO_RHI_NULL_NULL_DEVICE_HH
#define MIKOTO_RHI_NULL_NULL_DEVICE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Rhi/ContextProvider.hh>
#include <Rhi/CrashReporter.hh>
#include <Rhi/GpuDevice.hh>

namespace mikoto::rhi::null {

    /** There is no API behind it, so there is nothing to keep. */
    class ContextProvider final : public IContextProvider {
    public:
        explicit ContextProvider( const ContextProviderCreateInfo& createInfo );

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        MKT_NODISCARD auto CreateDevice( const GpuDeviceCreateInfo& createInfo ) -> eastl::unique_ptr<IGpuDevice> override;

        MKT_NODISCARD auto GetGraphicsApi() const -> GraphicsAPI override;
        MKT_NODISCARD auto GetValidationLevel() const -> ValidationLevel override;
        MKT_NODISCARD auto GetCrashDiagnosticsLevel() const -> CrashDiagnosticsLevel override;

        ~ContextProvider() override = default;

    private:
        GraphicsAPI mApi{};
    };

    /**
     * A device for machines without a GPU Device, such as a dedicated server: models, textures and scenes
     * load through it as through any other, and nothing is drawn. It makes no pipelines, so no scene renderer
     * runs on it.
     */
    class Device final : public IGpuDevice {
    public:
        explicit Device( const ContextProvider& provider );

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        auto UnMap( IBuffer* buffer ) -> void override;
        auto UpdateBindingTable( const BindingTableDescription& desc, BindingTableHandle table ) -> void override;
        
        auto RunGarbageCollection() -> void override;
        auto ReleaseDescriptorTableIndex( DescriptorTableHandle descriptorTable, core::u32 bindingIndex, DescriptorTableIndex index ) -> void override;
        
        auto WaitIdle() -> void override;
        
        auto SavePipelines() -> void override;
        
        MKT_NODISCARD auto CreateDenoiser( const DenoiserDescription & description ) -> DenoiserHandle override;
        MKT_NODISCARD auto GetDenoiserInputSizes( const DenoiserDescription & description ) -> DenoiserInputSizes override;
        
        MKT_NODISCARD auto CreateVideoDecoder( const VideoDecoderDescription& description ) -> VideoDecoderHandle override;
        MKT_NODISCARD auto CreateVideoEncoder( const VideoEncoderDescription& description ) -> VideoEncoderHandle override;

        MKT_NODISCARD auto CreateTexture( const TextureCreateDescription& description ) -> TextureHandle override;
        MKT_NODISCARD auto CreateTextureNative( ObjectType type, Object object, const TextureCreateDescription& description ) -> TextureHandle override;
        
        MKT_NODISCARD auto CreateBuffer( const BufferCreateDescription& description ) -> BufferHandle override;
        
        MKT_NODISCARD auto CreateMemoryBlock( const GpuMemoryBlockDescription& description ) -> GpuMemoryBlockHandle override;
        MKT_NODISCARD auto CreatePlacedTexture( const TextureCreateDescription& description, GpuMemoryBlockHandle block, core::usize offset ) -> TextureHandle override;
        
        MKT_NODISCARD auto SupportsPlacedResources() const -> bool override;
        
        MKT_NODISCARD auto GetMemoryRequirements( const TextureCreateDescription& description ) const -> GpuMemoryRequirements override;
        
        MKT_NODISCARD auto CreateSampler( const SamplerCreateDescription& description ) -> SamplerHandle override;
        
        MKT_NODISCARD auto CreatePipeline( const ComputePipelineDescription& description ) -> PipelineHandle override;
        MKT_NODISCARD auto CreatePipeline( const GraphicsPipelineDescription& description ) -> PipelineHandle override;
        
        MKT_NODISCARD auto IsFeatureSupported( GpuFeatureSupportFlags supportFlags ) const -> bool override;
        MKT_NODISCARD auto IsFeatureRequested( GpuFeatureSupportFlags requestFlags ) const -> bool override;
        MKT_NODISCARD auto SupportsBCTextureCompression() const -> bool override;
        MKT_NODISCARD auto SupportsASTCTextureCompression() const -> bool override;
        
        MKT_NODISCARD auto CreatePipeline( const RayTracingPipelineDescription& description ) -> RayTracingPipelineHandle override;
        
        MKT_NODISCARD auto CreateAccelStructure( const AccelStructureCreateDescription& description ) -> AccelStructureHandle override;
        MKT_NODISCARD auto GetRayTracingLimits() const -> RayTracingLimits override;
        
        MKT_NODISCARD auto CreateOpacityMicromap( const OpacityMicromapCreateDescription& description ) -> OpacityMicromapHandle override;
        
        MKT_NODISCARD auto CreateCommandList( QueueType queue ) -> CommandListHandle override;
        MKT_NODISCARD auto CreateCommandList( const CommandListCreateDescription& desc ) -> CommandListHandle override;
        
        MKT_NODISCARD auto CreateShader( const ShaderModuleCreateDescription& desc ) -> ShaderModuleHandle override;
        MKT_NODISCARD auto CreateShaderTable( const ShaderTableDescription& desc ) -> ShaderTableHandle override;
        
        MKT_NODISCARD auto CreateInputLayout( const InputLayoutCreateDescription& desc ) -> InputLayoutHandle override;
        
        MKT_NODISCARD auto CreateFence( core::u64 fenceInitialValue ) -> FenceHandle override;
        
        MKT_NODISCARD auto Map( IBuffer* buffer ) -> void* override;
        
        MKT_NODISCARD auto GetCopyAlignment() const -> CopyAlignment override;
        MKT_NODISCARD auto ReadTextureRegion( const ITexture* texture, const Rect& region, eastl::span<core::u8> destination ) -> bool override;
        MKT_NODISCARD auto CreateBindingLayout( const BindingLayoutDescription& desc ) -> BindingLayoutHandle override;
        MKT_NODISCARD auto CreatePipelineLayout( const PipelineLayoutCreateDescription& desc ) -> PipelineLayoutHandle override;
        MKT_NODISCARD auto CreateBindingTable( const BindingTableDescription& desc, BindingLayoutHandle layout ) -> BindingTableHandle override;
        
        MKT_NODISCARD auto CreateDescriptorTableLayout( const DescriptorTableLayoutDescription& desc ) -> BindingLayoutHandle override;
        MKT_NODISCARD auto CreateDescriptorTable( BindingLayoutHandle layout ) -> DescriptorTableHandle override;
        
        auto WriteDescriptorTable( DescriptorTableHandle descriptorTable, DescriptorTableIndex index, const BindingTableItem& item ) -> void override;
        
        MKT_NODISCARD auto WriteDescriptorTable( DescriptorTableHandle descriptorTable, const BindingTableItem& item ) -> DescriptorTableIndex override;
        
        MKT_NODISCARD auto GetDescriptorHeap() -> DescriptorHeap* override;
        
        MKT_NODISCARD auto CreateSwapChain( const SwapChainDescription& description ) -> SwapChainHandle override;
        
        MKT_NODISCARD auto CreateQueryPool( const QueryPoolDescription& description ) -> QueryPoolHandle override;
        
        MKT_NODISCARD auto GetQueryCapabilities( QueryType type, QueueType queue ) const -> QueryCapabilities override;
        
        MKT_NODISCARD auto GetQueue( QueueType type ) -> IQueue* override;
        MKT_NODISCARD auto SupportsSceneMultisampling( Multisampling samples ) const -> bool override;
        
        MKT_NODISCARD auto GetMaxSceneMultisampling() const -> Multisampling override;
        MKT_NODISCARD auto GetMemoryUsage() const -> core::usize override;
        MKT_NODISCARD auto GetProcessMemoryUsage() const -> ProcessGpuMemory override;
        
        MKT_NODISCARD auto GetMemoryTotal() const -> core::usize override;
        MKT_NODISCARD auto GetMemoryAvailable() const -> core::usize override;
        
        MKT_NODISCARD auto IsInitialized() const -> bool override;
        MKT_NODISCARD auto IsGraphicsApi( GraphicsAPI api ) const -> bool override;
        
        MKT_NODISCARD auto GetGraphicsApi() const -> GraphicsAPI override;
        MKT_NODISCARD auto GetDeviceName() const -> eastl::string_view override;
        MKT_NODISCARD auto GetVendorID() const -> eastl::string_view override;
        MKT_NODISCARD auto GetDriverVersion() const -> eastl::string_view override;
        
        MKT_NODISCARD auto GetClocks() const -> GpuClocks override;
        
        MKT_NODISCARD auto GetLifetimes() -> ResourceLifetimes * override;
        MKT_NODISCARD auto GetCrashDiagnostics() -> ICrashDiagnostics& override;

    private:
        bool mIsInitialized{};
        QueueHandle mQueue{};
        CrashReporter mCrashReporter;
    };
}// namespace mikoto::rhi::null

#endif// MIKOTO_RHI_NULL_NULL_DEVICE_HH
