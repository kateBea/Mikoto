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

#include <Memory/Allocator.hh>

#include <Renderer/Rhi/Vulkan/VulkanDevice.hh>
#include <Renderer/Rhi/Vulkan/VulkanHelpers.hh>
#include <Renderer/Rhi/Vulkan/VulkanMemoryAllocator.hh>
#include <Renderer/Rhi/Vulkan/VulkanMemoryBlock.hh>

namespace mikoto::renderer::vulkan {

    // Large blocks get memory of their own; VMA may put small ones together.
    static constexpr core::usize kDedicatedBytes{ MKT_MIBIBYTES( 1 ) };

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

        const bool isLarge{ mDescription.mSize >= kDedicatedBytes };

        VmaAllocationCreateInfo allocationInfo{};
        allocationInfo.flags = isLarge ? VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT : 0;
        allocationInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        allocationInfo.priority = 1.0f;

        auto* allocator{ core::checked_cast<Device*>( mDevice )->GetAllocator() };
        auto result{ allocator->AllocateMemory( requirements, allocationInfo, mAllocation, mAllocationInfo ) };

        // None of the allowed memory types is on the GPU Device: take what the driver allows. A full one is
        // another error, so nothing moves to system memory unnoticed.
        if ( result == VK_ERROR_FEATURE_NOT_PRESENT ) {
            allocationInfo.requiredFlags = 0;
            result = allocator->AllocateMemory( requirements, allocationInfo, mAllocation, mAllocationInfo );
        }

        if ( result == VK_ERROR_OUT_OF_DEVICE_MEMORY ) {
            MKT_CORE_LOGGER_WARN( "The graphics card has no {} {} in one piece for '{}'.",
                isLarge ? mDescription.mSize >> 20u : mDescription.mSize >> 10u, isLarge ? "MiB" : "KiB", mDebugName );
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

    auto MemoryBlock::GetAllocationInfo() const -> const VmaAllocationInfo& {
        return mAllocationInfo;
    }
}// namespace mikoto::renderer::vulkan
