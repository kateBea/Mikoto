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

#include <initializer_list>

#include <EASTL/vector.h>
#include <EASTL/algorithm.h>
#include <EASTL/numeric_limits.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Platform/Window.hh>
#include <Platform/Utility.hh>

#include <Renderer/Rhi/Vulkan/VulkanDevice.hh>
#include <Renderer/Rhi/Vulkan/VulkanHelpers.hh>
#include <Renderer/Rhi/Vulkan/VulkanInstance.hh>
#include <Renderer/Rhi/Vulkan/VulkanSwapchain.hh>

namespace mikoto::renderer::vulkan {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    static constexpr core::u64 kForever{ ( eastl::numeric_limits<core::u64>::max )() };

    SwapChain::SwapChain( const SwapChainDescription& description )
        : mDescription{ description } {
        mIsDestroyedAtOnce = true;

        if ( !mDescription.mWindow ) {
            MKT_THROW_INVALID_ARGUMENT( "A Vulkan swap chain needs a window." );
        }
    }

    SwapChain::~SwapChain() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto SwapChain::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( mDescription.mDimension.mWidth == 0 || mDescription.mDimension.mHeight == 0 ) {
            mDescription.mDimension = {
                .mWidth = core::as<core::u32>( mDescription.mWindow->GetWidth() ),
                .mHeight = core::as<core::u32>( mDescription.mWindow->GetHeight() )
            };
        }

        CreateSurface();
        mIsAllocated = true;

        if ( !Recreate() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot create a Vulkan swapchain for a zero-sized surface." );
        }
    }

    auto SwapChain::CreateSurface() -> void {
        MKT_BEGIN_PROFILER();
        auto* device{ core::checked_cast<Device*>( mDevice ) };
        const auto physicalDevice{ device->GetPhysicalDevice()->mPhysicalDevice };

        MKT_VK_CHECK( platform::CreateWindowVulkanSurface( *mDescription.mWindow, device->GetInstance().mInstance, &mSurface ) );

        mPresentQueue = core::checked_cast<Queue*>( device->GetQueue( QueueType::ePresent ) );
        VkBool32 supported{ VK_FALSE };

        if ( mPresentQueue ) {
            MKT_VK_CHECK( vkGetPhysicalDeviceSurfaceSupportKHR( physicalDevice, mPresentQueue->GetFamilyIndex(), mSurface, &supported ) );
        }

        if ( supported != VK_TRUE ) {
            MKT_THROW_RUNTIME_ERROR( "This Vulkan device cannot present to the window. Request WindowPresentation when creating it." );
        }

        core::u32 formatCount{};
        MKT_VK_CHECK( vkGetPhysicalDeviceSurfaceFormatsKHR( physicalDevice, mSurface, &formatCount, nullptr ) );
        mFormats.resize( formatCount );
        MKT_VK_CHECK( vkGetPhysicalDeviceSurfaceFormatsKHR( physicalDevice, mSurface, &formatCount, mFormats.data() ) );

        core::u32 modeCount{};
        MKT_VK_CHECK( vkGetPhysicalDeviceSurfacePresentModesKHR( physicalDevice, mSurface, &modeCount, nullptr ) );
        mPresentModes.resize( modeCount );
        MKT_VK_CHECK( vkGetPhysicalDeviceSurfacePresentModesKHR( physicalDevice, mSurface, &modeCount, mPresentModes.data() ) );

        if ( mFormats.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "The window's Vulkan surface has no formats." );
        }

        mSurfaceFormat = {
            .format = vulkan::GetFormat( mDescription.mFormat ),
            .colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR
        };

        // A single undefined format means the surface takes any.
        const bool available{ mFormats.front().format == VK_FORMAT_UNDEFINED ||
                              eastl::any_of( mFormats.begin(), mFormats.end(), [this]( const VkSurfaceFormatKHR& format ) {
                                  return format.format == mSurfaceFormat.format && format.colorSpace == mSurfaceFormat.colorSpace;
                              } ) };

        if ( !available ) {
            MKT_CORE_LOGGER_WARN( "The window has no surface of the requested format; presenting to the first one it offers." );
            mSurfaceFormat = mFormats.front();
        }
    }

    auto SwapChain::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        auto* device{ core::checked_cast<Device*>( mDevice ) };

        // Ensure the device is idle before destroying any swapchain-backed resources.
        device->WaitIdle();

        mImages.clear();
        mPresentSemaphores.clear();
        mAcquireSemaphores.clear();

        if ( mSwapChain != VK_NULL_HANDLE ) {
            vkDestroySwapchainKHR( device->GetDevice(), mSwapChain, nullptr );
            mSwapChain = VK_NULL_HANDLE;
        }

        ReleaseRetiredSwapchains( kForever );

        if ( mSurface != VK_NULL_HANDLE ) {
            vkDestroySurfaceKHR( device->GetInstance().mInstance, mSurface, nullptr );
            mSurface = VK_NULL_HANDLE;
        }

        mIsAllocated = false;
    }

    auto SwapChain::AcquireNextImage() -> SwapChainStatus {
        MKT_BEGIN_PROFILER();

        if ( !IsWindowVisible() ) {
            return SwapChainStatus::eUnavailable;
        }

        // Wayland never says that the size changed: there, the window takes the size of its images.
        // https://docs.vulkan.org/spec/latest/chapters/VK_KHR_surface/wsi.html
        const auto &size{ mDescription.mDimension };
        const bool isResized{ core::as<core::u32>( mDescription.mWindow->GetWidth() ) != size.mWidth || core::as<core::u32>( mDescription.mWindow->GetHeight() ) != size.mHeight };

        if ( mOutOfDate || isResized ) {
            return SwapChainStatus::eOutOfDate;
        }

        MKT_ASSERT( mAcquired == kNoSemaphore, "The acquired image was never submitted with AddAcquireWait." );

        auto* device{ core::checked_cast<Device*>( mDevice ) };
        const auto semaphoreIndex{ GetFreeAcquireSemaphore() };
        const VkSemaphore semaphore{ *mAcquireSemaphores[semaphoreIndex].mSemaphore };
        VkFence acquired{ VK_NULL_HANDLE };

        if ( !mRetiredSwapChains.empty() ) {
            const VkFenceCreateInfo info{ .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
            MKT_VK_CHECK( vkCreateFence( device->GetDevice(), &info, nullptr, &acquired ) );
        }

        const auto result{ vkAcquireNextImageKHR( device->GetDevice(), mSwapChain, kForever, semaphore, acquired, &mImageIndex ) };
        const bool succeeded{ result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR };
        device->ReportDeviceFault( result, "vkAcquireNextImageKHR" );

        if ( acquired != VK_NULL_HANDLE ) {
            VkResult waitResult{ VK_SUCCESS };

            if ( succeeded ) {
                waitResult = vkWaitForFences( device->GetDevice(), 1, &acquired, VK_TRUE, kForever );
            }

            device->ReportDeviceFault( waitResult, "vkWaitForFences (acquire)" );
            vkDestroyFence( device->GetDevice(), acquired, nullptr );
            MKT_VK_CHECK( waitResult );

            if ( succeeded ) {
                // Reacquisition plus the acquire fence proves this image's previous
                // presentation finished, including earlier retired swapchains.
                ReleaseRetiredSwapchains( mImagePresentSerials[mImageIndex] );
            }
        }

        if ( result == VK_ERROR_OUT_OF_DATE_KHR ) {
            mOutOfDate = true;
            return SwapChainStatus::eOutOfDate;
        }

        if ( !succeeded ) {
            MKT_THROW_RUNTIME_ERROR( "Failed to acquire a Vulkan swapchain image." );
        }

        // A suboptimal image is still acquired and has to be presented; Present asks for the resize.
        mAcquired = semaphoreIndex;
        return SwapChainStatus::eReady;
    }

    auto SwapChain::Present() -> SwapChainStatus {
        MKT_BEGIN_PROFILER();
        const VkSemaphore semaphore{ GetPresentSemaphore() };

        VkPresentInfoKHR presentInfo{ initializers::PresentInfoKHR() };
        presentInfo.swapchainCount = 1;
        presentInfo.pSwapchains = &mSwapChain;
        presentInfo.pImageIndices = &mImageIndex;

        // The submission with AddPresentSignal signals it.
        presentInfo.waitSemaphoreCount = 1;
        presentInfo.pWaitSemaphores = &semaphore;

        const auto result{ mPresentQueue->Present( presentInfo ) };

        if ( result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR ) {
            mImagePresentSerials[mImageIndex] = ++mPresentSerial;
        }

        if ( result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR ) {
            mOutOfDate = true;
            return SwapChainStatus::eOutOfDate;
        }

        if ( result != VK_SUCCESS ) {
            MKT_THROW_RUNTIME_ERROR( "Failed to present a Vulkan swapchain image." );
        }

        return SwapChainStatus::eReady;
    }

    auto SwapChain::OnResize( const Extent2D& dimensions ) -> void {
        MKT_BEGIN_PROFILER();

        if ( dimensions.mWidth == 0 || dimensions.mHeight == 0 ) {
            return;
        }

        mDescription.mDimension = dimensions;

        // Without a new swapchain the next acquisition asks again.
        mOutOfDate = !Recreate();
    }

    auto SwapChain::SetPresentMode( PresentMode presentMode ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mDescription.mPresentMode != presentMode ) {
            mDescription.mPresentMode = presentMode;
            mOutOfDate = true;
        }
    }

    auto SwapChain::GetExtent() const -> Extent2D {
        return mExtent;
    }

    auto SwapChain::GetImageFormat() const -> Format {
        return mDescription.mFormat;
    }

    auto SwapChain::GetPresentMode() const -> PresentMode {
        return mDescription.mPresentMode;
    }

    auto SwapChain::GetBackBufferCount() const -> core::u32 {
        return core::as<core::u32>( mImages.size() );
    }

    auto SwapChain::GetCurrentBackBufferIndex() const -> core::u32 {
        return mImageIndex;
    }

    auto SwapChain::GetCurrentBackBuffer() const -> TextureHandle {
        return GetBackBuffer( mImageIndex );
    }

    auto SwapChain::GetBackBuffer( core::usize imageIndex ) const -> TextureHandle {
        MKT_ASSERT( imageIndex < mImages.size(), "Index out of bounds." );
        return mImages[imageIndex];
    }

    auto SwapChain::TakeAcquireSemaphore( Queue& queue, core::u64 submission ) -> VkSemaphore {
        if ( mAcquired == kNoSemaphore ) {
            MKT_THROW_LOGIC_ERROR( "AddAcquireWait needs an acquired image, and only one submission may wait for it." );
        }

        auto& acquired{ mAcquireSemaphores[mAcquired] };
        acquired.mQueue = &queue;
        acquired.mSubmission = submission;
        mAcquired = kNoSemaphore;

        return *acquired.mSemaphore;
    }

    auto SwapChain::GetPresentSemaphore() const -> VkSemaphore {
        MKT_ASSERT( mImageIndex < mPresentSemaphores.size(), "Swapchain semaphore index out of bounds." );
        return *mPresentSemaphores[mImageIndex];
    }

    auto SwapChain::GetFreeAcquireSemaphore() -> core::usize {
        MKT_BEGIN_PROFILER();

        for ( core::usize index{}; index < mAcquireSemaphores.size(); ++index ) {
            auto& candidate{ mAcquireSemaphores[index] };

            if ( !candidate.mQueue || candidate.mQueue->GetCurrentTimeline() >= candidate.mSubmission ) {
                candidate.mQueue = nullptr;
                return index;
            }
        }

        auto semaphore{ core::checked_cast<Device*>( mDevice )->CreateBinarySemaphore() };
        semaphore->SetDebugName( string::Format( "SwapChain image available {}", mAcquireSemaphores.size() ) );
        mAcquireSemaphores.push_back( { .mSemaphore = eastl::move( semaphore ) } );

        return mAcquireSemaphores.size() - 1;
    }

    auto SwapChain::IsWindowVisible() const -> bool {
        return !mDescription.mWindow->IsMinimized() && mDescription.mWindow->GetWidth() > 0 && mDescription.mWindow->GetHeight() > 0;
    }

    auto SwapChain::SelectPresentMode() const -> VkPresentModeKHR {
        MKT_BEGIN_PROFILER();
        const auto select{ [this]( std::initializer_list<VkPresentModeKHR> preferred ) {
            for ( const auto mode: preferred ) {
                if ( eastl::find( mPresentModes.begin(), mPresentModes.end(), mode ) != mPresentModes.end() ) {
                    return mode;
                }
            }

            // The one mode every surface has.
            return VK_PRESENT_MODE_FIFO_KHR;
        } };

        switch ( mDescription.mPresentMode ) {
            case PresentMode::eTearing:
                return select( { VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR } );
            case PresentMode::eLowLatency:
                return select( { VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR } );
            case PresentMode::eVSyncAdaptive:
                return select( { VK_PRESENT_MODE_FIFO_RELAXED_KHR } );
            case PresentMode::eVSync:
                break;
        }

        return VK_PRESENT_MODE_FIFO_KHR;
    }

    auto SwapChain::ReleaseRetiredSwapchains( core::u64 completedPresent ) -> void {
        MKT_BEGIN_PROFILER();
        const auto device{ core::checked_cast<Device*>( mDevice )->GetDevice() };

        for ( auto it{ mRetiredSwapChains.begin() }; it != mRetiredSwapChains.end(); ) {
            if ( it->mAfterPresent > completedPresent ) {
                ++it;
                continue;
            }

            it->mImages.clear();
            it->mSemaphores.clear();
            vkDestroySwapchainKHR( device, it->mSwapchain, nullptr );
            it = mRetiredSwapChains.erase( it );
        }
    }

    auto SwapChain::Recreate() -> bool {
        MKT_BEGIN_PROFILER();
        auto* device{ core::checked_cast<Device*>( mDevice ) };
        device->WaitIdle();

        VkSurfaceCapabilitiesKHR capabilities{};
        MKT_VK_CHECK( vkGetPhysicalDeviceSurfaceCapabilitiesKHR( device->GetPhysicalDevice()->mPhysicalDevice, mSurface, &capabilities ) );

        // The surface dictates its size, unless its width is the largest number: then it takes ours.
        VkExtent2D extent{ capabilities.currentExtent };

        if ( extent.width == ( eastl::numeric_limits<core::u32>::max )() ) {
            extent.width = eastl::clamp( mDescription.mDimension.mWidth, capabilities.minImageExtent.width, capabilities.maxImageExtent.width );
            extent.height = eastl::clamp( mDescription.mDimension.mHeight, capabilities.minImageExtent.height, capabilities.maxImageExtent.height );
        }

        // TRANSFER_DST is largely supported, COLOR is supposed to be the guarantee. This is more of a sanity check.
        MKT_ASSERT( capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            "SwapChain image is expected to support TRANSFER_DST to blit to it." );

        // A minimize can happen after the window-size check. Keep the existing
        // swapchain and retry on a later frame instead of creating zero-sized images.
        if ( extent.width == 0 || extent.height == 0 ) {
            return false;
        }

        core::u32 imageCount{ eastl::max( capabilities.minImageCount, mDescription.mBackBufferCount ) };

        // Zero is no limit.
        if ( capabilities.maxImageCount > 0 ) {
            imageCount = eastl::min( imageCount, capabilities.maxImageCount );
        }

        VkSwapchainCreateInfoKHR createInfo{ initializers::SwapchainCreateInfoKHR() };
        createInfo.surface = mSurface;
        createInfo.minImageCount = imageCount;
        createInfo.imageFormat = mSurfaceFormat.format;
        createInfo.imageColorSpace = mSurfaceFormat.colorSpace;
        createInfo.imageExtent = extent;
        createInfo.imageArrayLayers = 1;

        // Drawn to, or copied to.
        createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

        // Drawing and presenting use the same queue family.
        createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        createInfo.clipped = VK_TRUE;
        createInfo.presentMode = SelectPresentMode();
        createInfo.oldSwapchain = mSwapChain;
        createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        createInfo.preTransform = capabilities.currentTransform;

        VkSwapchainKHR replacement{ VK_NULL_HANDLE };
        const auto result{ vkCreateSwapchainKHR( device->GetDevice(), &createInfo, nullptr, &replacement ) };

        if ( result == VK_ERROR_OUT_OF_DATE_KHR ) {
            // Another resize can race creation. The old swapchain is retired by
            // the call, so acquisition will request another recreation next frame.
            return false;
        }

        MKT_VK_CHECK( result );

        if ( mSwapChain != VK_NULL_HANDLE ) {
            // See Khronos' swapchain_recreation sample: graphics completion alone
            // does not prove the presentation engine released its wait semaphores.
            mRetiredSwapChains.push_back( RetiredSwapchain{
                .mSwapchain = mSwapChain,
                .mImages = eastl::move( mImages ),
                .mSemaphores = eastl::move( mPresentSemaphores ),
                .mAfterPresent = mPresentSerial + 1
            } );
        }

        mSwapChain = replacement;
        mExtent = { .mWidth = extent.width, .mHeight = extent.height };
        mImageIndex = 0;

        AcquireSwapChainImages();
        return true;
    }

    auto SwapChain::AcquireSwapChainImages() -> void {
        MKT_BEGIN_PROFILER();
        auto* device{ core::checked_cast<Device*>( mDevice ) };

        // The implementation may create more images than were asked for.
        core::u32 imageCount{};
        MKT_VK_CHECK( vkGetSwapchainImagesKHR( device->GetDevice(), mSwapChain, &imageCount, nullptr ) );

        eastl::vector<VkImage> images( imageCount );
        MKT_VK_CHECK( vkGetSwapchainImagesKHR( device->GetDevice(), mSwapChain, &imageCount, images.data() ) );

        mImages.clear();
        mPresentSemaphores.clear();
        mImagePresentSerials.assign( imageCount, 0 );

        for ( core::u32 index{}; index < imageCount; ++index ) {
            VkImageViewCreateInfo view{ initializers::ImageViewCreateInfo() };
            view.image = images[index];
            view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view.format = mSurfaceFormat.format;
            view.subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = 1
            };

            auto image{ device->CreateTexture( ExternalTextureDescription{
                .mWidth = mExtent.mWidth,
                .mHeight = mExtent.mHeight,
                .mSurfaceFormat = mDescription.mFormat,
                .mImageViewCreateInfo = view,
                .mIsSwapChainImage = true,
            } ) };

            if ( image.IsEmpty() ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot create the texture of a Vulkan swapchain image." );
            }

            image->SetDebugName( string::Format( "SwapChain image {}", index ) );
            mImages.emplace_back( eastl::move( image ) );

            // Waiting for a frame fence does not prove vkQueuePresentKHR has
            // consumed its wait semaphore. Reacquiring the same image and waiting
            // on its acquire semaphore makes this image's semaphore safe to reuse.
            auto semaphore{ device->CreateBinarySemaphore() };
            semaphore->SetDebugName( string::Format( "SwapChain render finished {}", index ) );
            mPresentSemaphores.emplace_back( eastl::move( semaphore ) );
        }
    }
}// namespace mikoto::renderer::vulkan
