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
#include <Renderer/Rhi/Vulkan/VulkanVideoSession.hh>

namespace mikoto::renderer::vulkan {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    static auto FindVideoMemory( const PhysicalDevice &device, u32 bits, VkMemoryPropertyFlags properties ) -> u32 {
        for ( u32 index{}; index < device.mMemoryProperties.memoryTypeCount; ++index ) {
            if ( ( bits & ( 1u << index ) ) &&
                 ( device.mMemoryProperties.memoryTypes[index].propertyFlags & properties ) == properties ) {
                return index;
            }
        }

        MKT_THROW_RUNTIME_ERROR( "No compatible memory type for Vulkan video resources." );
    }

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

    auto BindSessionMemory( Device &device, const VkVideoSessionKHR session ) -> eastl::vector<VmaAllocation> {
        u32 count{};
        MKT_VK_CHECK( vkGetVideoSessionMemoryRequirementsKHR( device.GetDevice(), session, &count, nullptr ) );
        eastl::vector<VkVideoSessionMemoryRequirementsKHR> requirements( count, initializers::VideoSessionMemoryRequirementsKHR() );
        MKT_VK_CHECK( vkGetVideoSessionMemoryRequirementsKHR( device.GetDevice(), session, &count, requirements.data() ) );
        eastl::vector<VkBindVideoSessionMemoryInfoKHR> bindings( count, initializers::BindVideoSessionMemoryInfoKHR() );
        eastl::vector<VmaAllocation> memory( count );

        // Prefer device-local storage while respecting each binding's memory requirements.
        auto *allocator{ device.GetAllocator() };
        VmaAllocationCreateInfo allocation{};
        allocation.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;

        for ( u32 index{}; index < count; ++index ) {
            const auto &requirement{ requirements[index] };
            VmaAllocationInfo info{};

            MKT_VK_CHECK( allocator->AllocateMemory( requirement.memoryRequirements, allocation, memory[index], info ) );

            bindings[index].memoryBindIndex = requirement.memoryBindIndex;
            bindings[index].memory = info.deviceMemory;
            bindings[index].memoryOffset = info.offset;
            bindings[index].memorySize = requirement.memoryRequirements.size;
        }

        MKT_VK_CHECK( vkBindVideoSessionMemoryKHR( device.GetDevice(), session, count, bindings.data() ) );

        return memory;
    }

    // =================================================
    // VideoImageStorage
    // =================================================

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

        // Query the actual video image before binding its memory, as in the Vulkan samples.
        // https://github.com/KhronosGroup/Vulkan-Tutorial/blob/main/attachments/24_texture_image.cpp
        auto *device{ core::checked_cast<Device *>( mDevice ) };

        MKT_VK_CHECK( vkCreateImage( device->GetDevice(), &mImageInfo, nullptr, &mImage ) );

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements( device->GetDevice(), mImage, &requirements );

        auto dedicated{ initializers::MemoryDedicatedAllocateInfo() };
        dedicated.image = mImage;

        auto memory{ initializers::MemoryAllocateInfo() };
        memory.pNext = &dedicated;
        memory.allocationSize = requirements.size;
        memory.memoryTypeIndex = FindVideoMemory( *device->GetPhysicalDevice(), requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );

        MKT_VK_CHECK( vkAllocateMemory( device->GetDevice(), &memory, nullptr, &mMemory ) );
        MKT_VK_CHECK( vkBindImageMemory( device->GetDevice(), mImage, mMemory, 0 ) );

        mImageInfo.pNext = nullptr;
        mProfile = nullptr;
        mIsAllocated = true;
    }

    auto VideoImageStorage::Destroy() -> void {
        if ( mImage ) {
            auto device{ core::checked_cast<Device *>( mDevice )->GetDevice() };
            vkDestroyImage( device, mImage, nullptr );
            vkFreeMemory( device, mMemory, nullptr );
            mMemory = VK_NULL_HANDLE;
            mImage = VK_NULL_HANDLE;
        }
    }

    VideoImageStorage::~VideoImageStorage() {
        Destroy();
    }

    auto VideoImageStorage::GetImage() const -> VkImage {
        return mImage;
    }
}// namespace mikoto::renderer::vulkan
