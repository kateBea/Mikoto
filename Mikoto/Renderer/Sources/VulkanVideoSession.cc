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

#include <EASTL/algorithm.h>

#include <Core/Exception.hh>

#include <Renderer/Rhi/Vulkan/VulkanDevice.hh>
#include <Renderer/Rhi/Vulkan/VulkanHelpers.hh>
#include <Renderer/Rhi/Vulkan/VulkanMemoryAllocator.hh>
#include <Renderer/Rhi/Vulkan/VulkanMemoryBlock.hh>
#include <Renderer/Rhi/Vulkan/VulkanVideoSession.hh>

namespace mikoto::renderer::vulkan {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    auto GetH264Level( const int level ) -> StdVideoH264LevelIdc {
        constexpr int levels[]{ 10, 11, 12, 13, 20, 21, 22, 30, 31, 32, 40, 41, 42, 50, 51, 52, 60, 61, 62 };

        for ( u32 index{}; index < eastl::size( levels ); ++index ) {
            if ( levels[index] == level ) {
                return static_cast<StdVideoH264LevelIdc>( index );
            }
        }

        MKT_THROW_RUNTIME_ERROR( "Unsupported H.264 level." );
    }

    auto RequireVideoFormat( Device &device, const VkVideoProfileInfoKHR &profile, VkImageUsageFlags usage ) -> void {
        auto profiles{ initializers::VideoProfileListInfoKHR() };
        profiles.profileCount = 1;
        profiles.pProfiles = &profile;

        auto info{ initializers::PhysicalDeviceVideoFormatInfoKHR() };
        info.pNext = &profiles;
        info.imageUsage = usage;

        u32 count{};
        MKT_VK_CHECK( vkGetPhysicalDeviceVideoFormatPropertiesKHR( device.GetPhysicalDevice()->mPhysicalDevice, &info, &count, nullptr ) );

        eastl::vector<VkVideoFormatPropertiesKHR> formats( count, initializers::VideoFormatPropertiesKHR() );
        MKT_VK_CHECK( vkGetPhysicalDeviceVideoFormatPropertiesKHR( device.GetPhysicalDevice()->mPhysicalDevice, &info, &count, formats.data() ) );

        if ( eastl::none_of( formats.begin(), formats.end(), []( const VkVideoFormatPropertiesKHR &format ) {
                 return format.format == VK_FORMAT_G8_B8R8_2PLANE_420_UNORM && format.imageTiling == VK_IMAGE_TILING_OPTIMAL;
             } ) ) {
            MKT_THROW_RUNTIME_ERROR( "Device has no NV12 images for this H.264 profile." );
        }
    }

    auto BindSessionMemory( Device &device, const VkVideoSessionKHR session ) -> eastl::vector<GpuMemoryBlockHandle> {
        u32 count{};
        MKT_VK_CHECK( vkGetVideoSessionMemoryRequirementsKHR( device.GetDevice(), session, &count, nullptr ) );
        eastl::vector<VkVideoSessionMemoryRequirementsKHR> requirements( count, initializers::VideoSessionMemoryRequirementsKHR() );
        MKT_VK_CHECK( vkGetVideoSessionMemoryRequirementsKHR( device.GetDevice(), session, &count, requirements.data() ) );
        eastl::vector<VkBindVideoSessionMemoryInfoKHR> bindings( count, initializers::BindVideoSessionMemoryInfoKHR() );
        eastl::vector<GpuMemoryBlockHandle> memory{};
        memory.reserve( count );

        for ( u32 index{}; index < count; ++index ) {
            const auto &needs{ requirements[index].memoryRequirements };

            auto handle{ device.CreateMemoryBlock( GpuMemoryBlockDescription{
                .mName = "Video session",
                .mSize = needs.size,
                .mAlignment = needs.alignment,
                .mMemoryTypeBits = needs.memoryTypeBits,
            } ) };

            if ( !handle ) {
                MKT_THROW_RUNTIME_ERROR( "The graphics card has no memory for a video session." );
            }

            const auto *block{ core::checked_cast<const MemoryBlock *>( handle.GetPtr() ) };
            const auto &info{ block->GetAllocationInfo() };

            bindings[index].memoryBindIndex = requirements[index].memoryBindIndex;
            bindings[index].memory = info.deviceMemory;
            bindings[index].memoryOffset = info.offset;
            bindings[index].memorySize = block->GetSize();

            memory.push_back( eastl::move( handle ) );
        }

        MKT_VK_CHECK( vkBindVideoSessionMemoryKHR( device.GetDevice(), session, count, bindings.data() ) );

        return memory;
    }

    // =================================================
    // VideoImageStorage
    // =================================================

    // In the memory statistics.
    static constexpr const char *kVideoImageName{ "Video image" };

    VideoImageStorage::VideoImageStorage( const VkVideoProfileInfoKHR &profile, const VkExtent2D extent, const VkImageUsageFlags usage, const u32 layers )
        : mProfile{ &profile } {
        mImageInfo = initializers::ImageCreateInfo();
        mImageInfo.imageType = VK_IMAGE_TYPE_2D;
        mImageInfo.format = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;
        mImageInfo.extent = { extent.width, extent.height, 1 };
        mImageInfo.mipLevels = 1;
        mImageInfo.arrayLayers = layers;
        mImageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        mImageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        mImageInfo.usage = usage;
        if ( usage & VK_IMAGE_USAGE_SAMPLED_BIT ) {
            mImageInfo.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
        }
    }

    auto VideoImageStorage::Initialize() -> void {
        auto profiles{ initializers::VideoProfileListInfoKHR() };
        profiles.profileCount = 1;
        profiles.pProfiles = mProfile;

        const VkFormat planeFormats[]{
            VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
            VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM
        };

        auto formats{ initializers::ImageFormatListCreateInfo() };
        formats.pNext = &profiles;
        formats.viewFormatCount = 3;
        formats.pViewFormats = planeFormats;
        mImageInfo.pNext = mImageInfo.flags ? static_cast<const void *>( &formats ) : &profiles;

        auto *device{ core::checked_cast<Device *>( mDevice ) };

        MKT_VK_CHECK( vkCreateImage( device->GetDevice(), &mImageInfo, nullptr, &mImage ) );

        BindMemory();

        mImageInfo.pNext = nullptr;
        mProfile = nullptr;
        mIsAllocated = true;
    }

    auto VideoImageStorage::BindMemory() -> void {
        auto *device{ core::checked_cast<Device *>( mDevice ) };

        VkMemoryDedicatedRequirements dedicated{ .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS };
        VkMemoryRequirements2 requirements{
            .sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2,
            .pNext = &dedicated,
        };
        const VkImageMemoryRequirementsInfo2 image{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2,
            .image = mImage,
        };
        vkGetImageMemoryRequirements2( device->GetDevice(), &image, &requirements );

        VmaAllocationInfo info{};

        if ( dedicated.requiresDedicatedAllocation == VK_TRUE ) {
            VmaAllocationCreateInfo allocation{};
            allocation.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
            allocation.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;

            auto *allocator{ device->GetAllocator() };
            MKT_VK_CHECK( allocator->AllocateImageMemory( mImage, allocation, mDedicatedMemory, info ) );
            allocator->SetAllocationName( mDedicatedMemory, kVideoImageName );
            mMemoryRecord.Set( kVideoImageName, info.size );
        }
        else {
            const auto &needs{ requirements.memoryRequirements };

            mMemory = device->CreateMemoryBlock( GpuMemoryBlockDescription{
                .mName = kVideoImageName,
                .mSize = needs.size,
                .mAlignment = needs.alignment,
                .mMemoryTypeBits = needs.memoryTypeBits,
            } );

            if ( !mMemory ) {
                MKT_THROW_RUNTIME_ERROR( "The graphics card has no memory for a video image." );
            }

            info = core::checked_cast<const MemoryBlock *>( mMemory.GetPtr() )->GetAllocationInfo();
        }

        MKT_VK_CHECK( vkBindImageMemory( device->GetDevice(), mImage, info.deviceMemory, info.offset ) );
    }

    auto VideoImageStorage::Destroy() -> void {
        if ( !mImage ) {
            return;
        }

        auto *device{ core::checked_cast<Device *>( mDevice ) };
        vkDestroyImage( device->GetDevice(), mImage, nullptr );
        mImage = VK_NULL_HANDLE;

        // Memory goes after the image that is bound to it.
        mMemory.Reset();

        if ( mDedicatedMemory ) {
            device->GetAllocator()->FreeMemory( mDedicatedMemory );
            mMemoryRecord.Clear();
            mDedicatedMemory = VK_NULL_HANDLE;
        }
    }

    VideoImageStorage::~VideoImageStorage() {
        Destroy();
    }

    auto VideoImageStorage::GetImage() const -> VkImage {
        return mImage;
    }
}// namespace mikoto::renderer::vulkan
