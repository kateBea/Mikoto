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

#ifndef MIKOTO_RENDERER_RHI_VULKAN_VULKAN_SWAPCHAIN_HH
#define MIKOTO_RENDERER_RHI_VULKAN_VULKAN_SWAPCHAIN_HH

#include <EASTL/vector.h>

#include <volk.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Resource.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/SwapChain.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Rhi/Vulkan/VulkanTexture.hh>
#include <Renderer/Rhi/Vulkan/VulkanInstance.hh>

namespace mikoto::renderer::vulkan {

    class BinarySemaphore;

    struct SwapChainCreateInfo {
        const PhysicalDevice* mPhysicalDevice{};

        core::u32 mWidth{};
        core::u32 mHeight{};

        VkSurfaceKHR mSurface{};
        rhi::RefreshRate mRefreshRate{ rhi::RefreshRate::eUnlimited };

        rhi::Format mFormat{ rhi::Format::eBGRA8_UNORM };
    };

    class SwapChain final : public rhi::DeviceObject {
    public:
        explicit SwapChain( const SwapChainCreateInfo& createInfo );

        using renderer::rhi::DeviceObject::Initialize;

        // If changed a call to OnResize is required to apply changes
        auto SetRefreshType( rhi::RefreshRate type ) -> void;

        auto OnResize( core::u32 width, core::u32 height ) -> bool;

        MKT_NODISCARD auto GetWidth() const -> core::u32;
        MKT_NODISCARD auto GetHeight() const -> core::u32;

        MKT_NODISCARD auto GetImageCount() const -> core::usize;
        MKT_NODISCARD auto GetImage( core::usize index ) -> rhi::TextureHandle;
        /** The presentation wait semaphore belongs to the acquired image, not a frame slot. */
        MKT_NODISCARD auto GetRenderFinishedSemaphore( core::usize imageIndex ) const -> core::Ref<BinarySemaphore>;
        MKT_NODISCARD auto GetFormat() -> rhi::Format;

        MKT_NODISCARD auto Present( core::u32 imageIndex ) -> VkResult;
        MKT_NODISCARD auto GetNextImageIndex( core::u32& imageIndex, const BinarySemaphore* waitSemaphore ) -> VkResult;

        ~SwapChain() override;

    private:
        // [Internal types]
        struct RetiredSwapchain {
            VkSwapchainKHR mSwapchain{ VK_NULL_HANDLE };
            eastl::vector<rhi::TextureHandle> mImages;
            eastl::vector<core::Ref<BinarySemaphore>> mSemaphores;
            core::u64 mAfterPresent{};
        };

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto Recreate() -> bool;
        auto AcquireSwapChainImages() -> void;
        auto ReleaseRetiredSwapchains( core::u64 completedPresent ) -> void;

    private:
        core::u32 mWidth{};
        core::u32 mHeight{};

        const PhysicalDevice* mPhysicalDevice{};

        VkSurfaceKHR mSurface{};
        VkColorSpaceKHR mColorSpace{ VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
        VkFormat mSurfaceSupportedFormat{};
        VkSurfaceCapabilitiesKHR mSurfaceCapabilities{};

        eastl::vector<rhi::TextureHandle> mImages{};
        eastl::vector<core::Ref<BinarySemaphore>> mRenderFinishedSemaphores{};

        VkPresentModeKHR mPresentMode{};

        VkSwapchainKHR mSwapChain{ VK_NULL_HANDLE };
        eastl::vector<RetiredSwapchain> mRetiredSwapChains{};
        eastl::vector<core::u64> mImagePresentSerials;
        core::u64 mPresentSerial{};

        rhi::IQueue* mPresentQueue{};
        rhi::Format mFormat{ rhi::Format::eBGRA8_UNORM };
        rhi::RefreshRate mRefreshRate{ rhi::RefreshRate::eUnlimited };
    };

    using VulkanSwapChainHandle = core::Ref<SwapChain>;

}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_SWAPCHAIN_HH

