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

#include <vk_mem_alloc.h>
#include <volk.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Renderer/Rhi/Vulkan/VulkanDevice.hh>
#include <Renderer/Rhi/Vulkan/VulkanHelpers.hh>
#include <Renderer/Rhi/Vulkan/VulkanMemoryAllocator.hh>
#include <Renderer/Rhi/Vulkan/VulkanMemoryBlock.hh>

namespace mikoto::renderer::vulkan {

    MemoryBlock::MemoryBlock( const rhi::GpuMemoryBlockDescription& description )
        : mDescription{ description } {
        mDebugName = description.mName;
    }

    MemoryBlock::~MemoryBlock() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto MemoryBlock::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        const VkMemoryRequirements requirements{
            .size = mDescription.mSize,
            .alignment = mDescription.mAlignment,
            .memoryTypeBits = mDescription.mMemoryTypeBits,
        };

        // One VkDeviceMemory per block: transient images are bound at offsets
        // computed by the frame graph, never sub-allocated by VMA.
        VmaAllocationCreateInfo allocationInfo{};
        allocationInfo.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
        allocationInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        allocationInfo.priority = 1.0f;

        auto* allocator{ core::checked_cast<Device*>( mDevice )->GetAllocator() };
        const auto result{ allocator->AllocateMemory( requirements, allocationInfo, mAllocation, mAllocationInfo ) };

        if ( result == VK_ERROR_OUT_OF_DEVICE_MEMORY ) {
            MKT_CORE_LOGGER_WARN( "The graphics card has no {} MiB in one piece for '{}'.", mDescription.mSize >> 20u, mDebugName );
            mAllocation = VK_NULL_HANDLE;
            return;
        }

        MKT_VK_CHECK( result );

        allocator->SetAllocationName( mAllocation, mDebugName.c_str() );
        mMemoryRecord.Set( mDebugName, mAllocationInfo.size );

        mIsAllocated = true;
    }

    auto MemoryBlock::Destroy() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsAllocated ) {
            return;
        }

        auto* allocator{ core::checked_cast<Device*>( mDevice )->GetAllocator() };
        allocator->FreeMemory( mAllocation );
        mMemoryRecord.Clear();

        mAllocation = VK_NULL_HANDLE;
        mIsAllocated = false;
    }

    auto MemoryBlock::GetSize() const -> core::usize {
        return mDescription.mSize;
    }

    auto MemoryBlock::GetMemoryClass() const -> rhi::GpuMemoryClass {
        return mDescription.mClass;
    }

    auto MemoryBlock::GetAllocation() const -> VmaAllocation {
        return mAllocation;
    }
}// namespace mikoto::renderer::vulkan
