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

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <volk.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Resource.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/SwapChain.hh>
#include <Renderer/Rhi/Vulkan/VulkanTexture.hh>

namespace mikoto::renderer::vulkan {

    class Queue;
    class BinarySemaphore;

    /**
     * Owns the window's surface and every binary semaphore.
     *
     * An image has one semaphore for presentation: getting the image back proves the last
     * one was consumed. Semaphores for acquisition come from a pool, since the swap chain
     * does not know how many frames are in flight. One is free again once the submission
     * that waited on it has finished.
     */
    class SwapChain final : public rhi::ISwapChain {
    public:
        explicit SwapChain( const rhi::SwapChainDescription& description );

        using renderer::rhi::DeviceObject::Initialize;

        MKT_NODISCARD auto AcquireNextImage() -> rhi::SwapChainStatus override;
        MKT_NODISCARD auto Present() -> rhi::SwapChainStatus override;

        auto OnResize( const rhi::Extent2D& dimensions ) -> void override;
        auto SetPresentMode( rhi::PresentMode presentMode ) -> void override;

        MKT_NODISCARD auto GetExtent() const -> rhi::Extent2D override;
        MKT_NODISCARD auto GetImageFormat() const -> rhi::Format override;
        MKT_NODISCARD auto GetPresentMode() const -> rhi::PresentMode override;
        MKT_NODISCARD auto GetBackBufferCount() const -> core::u32 override;
        MKT_NODISCARD auto GetCurrentBackBufferIndex() const -> core::u32 override;
        MKT_NODISCARD auto GetCurrentBackBuffer() const -> rhi::TextureHandle override;
        MKT_NODISCARD auto GetBackBuffer( core::usize imageIndex ) const -> rhi::TextureHandle override;

        // Vulkan specifics, for the queue that submits with SubmitInfo::mAcquireWaits and mPresentSignals.

        /** Hands the acquired image's semaphore to the submission @p submission of @p queue. */
        MKT_NODISCARD auto TakeAcquireSemaphore( Queue& queue, core::u64 submission ) -> VkSemaphore;
        MKT_NODISCARD auto GetPresentSemaphore() const -> VkSemaphore;

        ~SwapChain() override;

    private:
        // [Internal types]
        struct AcquireSemaphore {
            core::Ref<BinarySemaphore> mSemaphore{};

            // The submission that waits on it; no queue while it is free.
            Queue* mQueue{};
            core::u64 mSubmission{};
        };

        struct RetiredSwapchain {
            VkSwapchainKHR mSwapchain{ VK_NULL_HANDLE };
            eastl::vector<rhi::TextureHandle> mImages{};
            eastl::vector<core::Ref<BinarySemaphore>> mSemaphores{};
            core::u64 mAfterPresent{};
        };

    private:
        // [Internal constants]
        static constexpr core::usize kNoSemaphore{ ~core::usize{} };

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto CreateSurface() -> void;
        auto AcquireSwapChainImages() -> void;
        auto ReleaseRetiredSwapchains( core::u64 completedPresent ) -> void;

        MKT_NODISCARD auto Recreate() -> bool;
        MKT_NODISCARD auto IsWindowVisible() const -> bool;
        MKT_NODISCARD auto SelectPresentMode() const -> VkPresentModeKHR;
        MKT_NODISCARD auto GetFreeAcquireSemaphore() -> core::usize;

    private:
        rhi::SwapChainDescription mDescription{};
        rhi::Extent2D mExtent{};

        // The window's surface and what it offers.
        VkSurfaceKHR mSurface{ VK_NULL_HANDLE };
        eastl::vector<VkSurfaceFormatKHR> mFormats{};
        eastl::vector<VkPresentModeKHR> mPresentModes{};
        VkSurfaceFormatKHR mSurfaceFormat{};

        VkSwapchainKHR mSwapChain{ VK_NULL_HANDLE };
        eastl::vector<RetiredSwapchain> mRetiredSwapChains{};

        // Per image.
        eastl::vector<rhi::TextureHandle> mImages{};
        eastl::vector<core::u64> mImagePresentSerials{};
        eastl::vector<core::Ref<BinarySemaphore>> mPresentSemaphores{};

        eastl::vector<AcquireSemaphore> mAcquireSemaphores{};
        core::usize mAcquired{ kNoSemaphore };

        core::u32 mImageIndex{};
        core::u64 mPresentSerial{};
        Queue* mPresentQueue{};

        // The surface or the presentation mode changed: the next acquisition asks for a resize.
        bool mOutOfDate{ false };
    };

    using VulkanSwapChainHandle = core::Ref<SwapChain>;

}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_SWAPCHAIN_HH
