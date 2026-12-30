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

#ifndef MIKOTO_RENDERER_RHI_VULKAN_VULKAN_TEXTURE_HH
#define MIKOTO_RENDERER_RHI_VULKAN_VULKAN_TEXTURE_HH

#include <volk.h>

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/GpuMemory.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Vulkan/VulkanMemoryAllocator.hh>

namespace mikoto::renderer::vulkan {

    class Sampler final : public rhi::ISampler {
    public:
        explicit Sampler( const rhi::SamplerCreateDescription &desc );

        MKT_NODISCARD operator VkSampler() const;

        auto SetDebugName( eastl::string_view name ) -> void override;

        MKT_NODISCARD auto GetMipLevels() const -> float override;
        MKT_NODISCARD auto GetWrapU() const -> rhi::SamplerWrapMode override;
        MKT_NODISCARD auto GetWrapV() const -> rhi::SamplerWrapMode override;
        MKT_NODISCARD auto GetWrapW() const -> rhi::SamplerWrapMode override;
        MKT_NODISCARD auto GetMinFilter() const -> rhi::SamplerFilter override;
        MKT_NODISCARD auto GetMagFilter() const -> rhi::SamplerFilter override;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        ~Sampler() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        VkSampler mSampler{ VK_NULL_HANDLE };
        VkSamplerCreateInfo mCreateInfo{};

        core::f32 mMipLevels{ 1.0f };
        rhi::Color mBorderColor{};

        rhi::SamplerFilter mMinFilter{ rhi::SamplerFilter::eNearest };
        rhi::SamplerFilter mMagFilter{ rhi::SamplerFilter::eNearest };
        rhi::SamplerWrapMode mWrapU{ rhi::SamplerWrapMode::eRepeat };
        rhi::SamplerWrapMode mWrapV{ rhi::SamplerWrapMode::eRepeat };
        rhi::SamplerWrapMode mWrapW{ rhi::SamplerWrapMode::eRepeat };
    };

    struct ExternalTextureDescription {
        core::u32 mWidth{};
        core::u32 mHeight{};

        rhi::Format mSurfaceFormat{};
        VkImageViewCreateInfo mImageViewCreateInfo{};

        // TODO: Copying to the swapchain is not actually a guaranteed supported operation
        // approrpiate flag must be set and support must be first queried. See
        // swapchain creation. Even though is very rare not supporting this.
        // https://vulkan.gpuinfo.org/listsurfaceusageflags.php
        rhi::TextureUsageFlags mUsage{ rhi::TextureUsageFlagsBits::RenderTarget | 
            rhi::TextureUsageFlagsBits::CopyDest };
        core::Ref<core::Resource> mOwner{};

        /** The swap chain waits for the GPU Device itself, and needs its images gone at once. */
        bool mIsSwapChainImage{};
    };

    class Texture final : public rhi::ITexture {
    public:
        explicit Texture( const rhi::TextureCreateDescription &data );
        explicit Texture( const ExternalTextureDescription &spec );

        auto SetDebugName( eastl::string_view name ) -> void override;

        // Binds the image into @p block at @p offset instead of a dedicated
        // allocation. Must be called before Initialize; the block stays alive.
        auto SetPlacement( rhi::GpuMemoryBlockHandle block, core::usize offset ) -> void;

        MKT_NODISCARD operator VkImage() const;

        // Native creation parameters, available before the image exists.
        MKT_NODISCARD auto GetImageCreateInfo() const -> VkImageCreateInfo;

        MKT_NODISCARD auto GetStorageSizeBytes() const -> core::usize override;

        MKT_NODISCARD auto GetWidth() const -> core::u32 override;
        MKT_NODISCARD auto GetDepth() const -> core::u32 override;
        MKT_NODISCARD auto GetHeight() const -> core::u32 override;
        MKT_NODISCARD auto GetFormat() const -> rhi::Format override;
        MKT_NODISCARD auto GetInitialLayout() const -> rhi::TextureLayoutFlags override;

        MKT_NODISCARD auto GetTextureUsage() const -> rhi::TextureUsageFlags override;

        MKT_NODISCARD auto GetMipLevelCount() const -> core::u32 override;
        MKT_NODISCARD auto GetSampleCount() const -> rhi::Multisampling override;
        MKT_NODISCARD auto GetDimension() const -> rhi::TextureDimension override;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        MKT_NODISCARD auto GetAspectMask() const -> VkImageAspectFlags;

        MKT_NODISCARD auto GetRenderView( core::u32 mipLevel, core::u32 face = 0 ) const -> const VkImageView &;

        ~Texture() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto CopyInitialData( const rhi::TextureData &data ) -> void;

    private:
        core::u32 mWidth{};
        core::u32 mHeight{};
        core::u32 mDepth{ 1 };
        core::u32 mMipCount{ 1 };

        rhi::TextureData mInitialData{};

        rhi::Format mFormat{ rhi::Format::eUnknown };
        rhi::TextureDimension mDimension{ rhi::TextureDimension::eInvalid };

        rhi::TextureLayoutFlags mInitialLayout{ rhi::TextureLayoutBits::Unknown };

        rhi::TextureSubresourceSet mSubResources{};
        rhi::Multisampling mMultisampling{ rhi::Multisampling::eMsaaX1 };
        rhi::TextureUsageFlags mTextureUsage{ rhi::TextureUsageFlagsBits::ShaderResource };

        VkImageAspectFlags mAspectFlags{};
        ImageAllocation mImageAllocation{};

        // Placed (aliased) storage; empty for dedicated allocations.
        rhi::GpuMemoryBlockHandle mPlacementBlock{};
        core::usize mPlacementOffset{};

        // For every face we keep a list of mips
        // For every mip we keep a view
        // This account for stuff like IBL Prefilter map where you have
        // multiple mips per face
        eastl::vector<eastl::vector<VkImageView>> mImageViewRtvList{};
        VkImageView mImageViewSrv{};

        VkImageViewCreateInfo mImageViewCreateInfo{};

        bool mIsImageExternal{ false };
        core::Ref<core::Resource> mExternalOwner{};
    };
}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_TEXTURE_HH
