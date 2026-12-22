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

#ifndef MIKOTO_RENDERER_RHI_D3D12_D3D12_TEXTURE_HH
#define MIKOTO_RENDERER_RHI_D3D12_D3D12_TEXTURE_HH

#include <mutex>

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Platform.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/GpuMemory.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Types.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <directx/d3d12.h>
#include <directx/d3dx12.h>

#include <Platform/Windows/Windows.hh>

#include <Renderer/Rhi/D3D12/D3D12MemoryAllocator.hh>
#include <Renderer/Rhi/D3D12/Direct3D12Helpers.hh>

namespace mikoto::renderer::d3d12 {

    class DeviceResources;

    class Sampler final : public rhi::ISampler {
    public:
        explicit Sampler( const rhi::SamplerCreateDescription &desc, DeviceResources &resources );

        auto AllocateSampler( D3D12_CPU_DESCRIPTOR_HANDLE handle ) -> void;

        auto SetDebugName( eastl::string_view name ) -> void override;

        MKT_NODISCARD auto GetMipLevels() const -> float override;
        MKT_NODISCARD auto GetWrapU() const -> rhi::SamplerWrapMode override;
        MKT_NODISCARD auto GetWrapV() const -> rhi::SamplerWrapMode override;
        MKT_NODISCARD auto GetWrapW() const -> rhi::SamplerWrapMode override;
        MKT_NODISCARD auto GetMinFilter() const -> rhi::SamplerFilter override;
        MKT_NODISCARD auto GetMagFilter() const -> rhi::SamplerFilter override;

        MKT_NODISCARD auto GetSamplerIndex() const -> DescriptorIndex;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        ~Sampler() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        float mMipLevels{ 1.0f };

        rhi::SamplerFilter mMinFilter{ rhi::SamplerFilter::eNearest };
        rhi::SamplerFilter mMagFilter{ rhi::SamplerFilter::eNearest };
        rhi::SamplerWrapMode mWrapU{ rhi::SamplerWrapMode::eRepeat };
        rhi::SamplerWrapMode mWrapV{ rhi::SamplerWrapMode::eRepeat };
        rhi::SamplerWrapMode mWrapW{ rhi::SamplerWrapMode::eRepeat };

        rhi::Color mBorderColor{};

        D3D12_SAMPLER_DESC mSamplerDescription{};

        // For shader model 6.6
        DescriptorIndex mSamplerResourceIndex{ kInvalidDescriptorIndex };
    };

    struct ExternalTextureDescription {
        core::u32 mWidth{};
        core::u32 mHeight{};
        rhi::Format mFormat{ rhi::Format::eBGRA8_UNORM };

        rhi::TextureUsageFlags mTextureUsage{};

        Microsoft::WRL::ComPtr<ID3D12Resource> mImageResource{};
        rhi::DeviceObjectHandle mStorageOwner{};
        core::u32 mPlaneSlice{};
    };

    class Texture : public rhi::ITexture {
    public:
        explicit Texture( const ExternalTextureDescription &spec, DeviceResources &resources );
        explicit Texture( const rhi::TextureCreateDescription &desc, DeviceResources &resources );

        MKT_NODISCARD operator ID3D12Resource *() const;

        auto SetDebugName( eastl::string_view name ) -> void override;

        // Creates the resource inside @p block at @p offset instead of a dedicated
        // allocation. Must be called before Initialize; the block stays alive.
        auto SetPlacement( rhi::GpuMemoryBlockHandle block, core::usize offset ) -> void;

        auto CreateSrv( core::usize descriptor, rhi::TextureSubresourceSet subResources, rhi::Format format = rhi::Format::eUnknown, rhi::TextureDimension dimension = rhi::TextureDimension::eInvalid ) const -> void;
        auto CreateUav( core::usize descriptor, rhi::TextureSubresourceSet subResources, rhi::Format format = rhi::Format::eUnknown, rhi::TextureDimension dimension = rhi::TextureDimension::eInvalid ) const -> void;

        auto CreateDsv( core::usize descriptor, rhi::TextureSubresourceSet subResources, bool isReadOnly = false ) const -> void;
        auto CreateRtv( core::usize descriptor, rhi::TextureSubresourceSet subResources, rhi::Format format = rhi::Format::eUnknown ) const -> void;

        // Native resource description, available before the resource exists.
        MKT_NODISCARD auto GetResourceDescription() const -> D3D12_RESOURCE_DESC;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        MKT_NODISCARD auto GetResourceIndex() const -> DescriptorIndex;

        MKT_NODISCARD auto GetStorageSizeBytes() const -> core::usize override;

        MKT_NODISCARD auto GetFormat() const -> rhi::Format override;
        MKT_NODISCARD auto GetInitialLayout() const -> rhi::TextureLayoutFlags override;

        MKT_NODISCARD auto GetWidth() const -> core::u32 override;
        MKT_NODISCARD auto GetDepth() const -> core::u32 override;
        MKT_NODISCARD auto GetHeight() const -> core::u32 override;

        // Maybe move to assets these are asset properties
        MKT_NODISCARD auto GetImage() const -> asset::ImageHandle override;
        MKT_NODISCARD auto GetTextureUsage() const -> rhi::TextureUsageFlags override;

        MKT_NODISCARD auto GetSizeBytes() const -> core::usize override;
        MKT_NODISCARD auto GetDimension() const -> rhi::TextureDimension override;

        MKT_NODISCARD auto GetMipLevelCount() const -> core::u32 override;
        MKT_NODISCARD auto GetSampleCount() const -> rhi::Multisampling override;

        MKT_NODISCARD auto GetRtvDescriptorIndex() const -> DescriptorIndex;
        MKT_NODISCARD auto GetDsvDescriptorIndex() const -> DescriptorIndex;

        MKT_NODISCARD auto GetRtvDescriptorIndex( rhi::TextureSubresourceSet subresources ) -> DescriptorIndex;
        MKT_NODISCARD auto GetDsvDescriptorIndex( rhi::TextureSubresourceSet subresources, bool readOnly = false ) -> DescriptorIndex;

        ~Texture() override;

    private:
        // [Internal types]
        struct AttachmentView {
            rhi::TextureSubresourceSet mSubResources{};
            DescriptorIndex mIndex{ kInvalidDescriptorIndex };
            bool mReadOnly{};
        };

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto InitInitialData2D( memory::BufferSpanHandle buffer ) -> void;
        auto InitInitialDataCube( memory::BufferSpanHandle buffer ) -> void;

        MKT_NODISCARD auto NormalizeSubResources( rhi::TextureSubresourceSet subResources ) const -> rhi::TextureSubresourceSet;

    private:
        core::u32 mWidth{};
        core::u32 mHeight{};
        core::u32 mDepth{ 1 };
        core::u32 mMipCount{ 1 };

        asset::ImageHandle mImageData{};
        memory::BufferSpanHandle mBufferSpan{};

        rhi::Format mFormat{ rhi::Format::eUnknown };
        rhi::TextureDimension mDimension{ rhi::TextureDimension::eInvalid };

        rhi::TextureLayoutFlags mInitialLayout{ rhi::TextureLayoutBits::Unknown };

        rhi::TextureUsageFlags mTextureUsage{ rhi::TextureUsageFlagsBits::ShaderResource };

        rhi::Multisampling mMultisampling{ rhi::Multisampling::eMsaaX1 };

        rhi::TextureSubresourceSet mSubResources{};

        // Keep external memory alive until the native resource reference is released.
        rhi::DeviceObjectHandle mExternalStorageOwner{};
        ImageAllocation mImageAllocation{};

        // Placed (aliased) storage; empty for dedicated allocations.
        rhi::GpuMemoryBlockHandle mPlacementBlock{};
        core::usize mPlacementOffset{};
        bool mKeepInitializerResources{ false };

        DeviceResources *mResources{};

        bool mIsExternalImage{};
        core::u32 mPlaneSlice{};

        D3D12_CLEAR_VALUE mOptimizedClearValue{};

        DescriptorIndex mRtvDescriptorIndex{ kInvalidDescriptorIndex };
        DescriptorIndex mDsvDescriptorIndex{ kInvalidDescriptorIndex };

        std::mutex mViewMutex{};
        eastl::vector<AttachmentView> mRenderTargetViews{};
        eastl::vector<AttachmentView> mDepthStencilViews{};

        // For shader model 6.6
        DescriptorIndex mShaderResourceIndex{ kInvalidDescriptorIndex };
    };

}// namespace mikoto::renderer::d3d12

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_TEXTURE_HH
