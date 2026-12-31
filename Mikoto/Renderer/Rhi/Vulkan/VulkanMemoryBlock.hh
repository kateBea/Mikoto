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

#ifndef MIKOTO_RENDERER_RHI_VULKAN_VULKAN_MEMORY_BLOCK_HH
#define MIKOTO_RENDERER_RHI_VULKAN_VULKAN_MEMORY_BLOCK_HH

#include <vk_mem_alloc.h>
#include <volk.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/GpuMemory.hh>

namespace mikoto::renderer::vulkan {

    /** Memory from VMA, on the GPU Device where the allowed types have any: placed images alias it, video sessions bind it. */
    class MemoryBlock final : public rhi::IGpuMemoryBlock {
    public:
        explicit MemoryBlock( const rhi::GpuMemoryBlockDescription& description );

        MKT_NODISCARD auto GetAllocation() const -> VmaAllocation;

        /** Where the memory is, for what binds it without VMA. */
        MKT_NODISCARD auto GetAllocationInfo() const -> const VmaAllocationInfo&;

        MKT_NODISCARD auto GetSize() const -> core::usize override;
        MKT_NODISCARD auto GetMemoryClass() const -> rhi::GpuMemoryClass override;

        ~MemoryBlock() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        rhi::GpuMemoryBlockDescription mDescription{};

        VmaAllocation mAllocation{ VK_NULL_HANDLE };
        VmaAllocationInfo mAllocationInfo{};
    };
}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_MEMORY_BLOCK_HH
