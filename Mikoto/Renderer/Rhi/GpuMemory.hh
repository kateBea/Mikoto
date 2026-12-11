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

#ifndef MIKOTO_RENDERER_RHI_GPU_MEMORY_HH
#define MIKOTO_RENDERER_RHI_GPU_MEMORY_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/DeviceObject.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer::rhi {

    /**
     * Resource categories that may share one placed-resource memory block.
     * D3D12 resource heap tier 1 cannot mix them; Vulkan also groups by memory type.
     */
    enum class GpuMemoryClass {
        eBuffers,
        eRenderTargets,
        eTextures,
    };

    /** Size and placement rules for one resource created inside a memory block. */
    struct GpuMemoryRequirements {
        core::usize mSize{};
        core::usize mAlignment{ 1 };

        // Vulkan memory types able to hold the resource; D3D12 reports every type.
        core::u32 mMemoryTypeBits{ ~0u };
        GpuMemoryClass mClass{ GpuMemoryClass::eTextures };
    };

    /** Creation parameters for raw device memory used by placed (aliased) resources. */
    struct GpuMemoryBlockDescription {
        eastl::string mName{};

        core::usize mSize{};
        core::usize mAlignment{ 1 };

        core::u32 mMemoryTypeBits{ ~0u };
        GpuMemoryClass mClass{ GpuMemoryClass::eTextures };
    };

    /**
     * Device-local memory without a resource of its own.
     *
     * Placed resources keep their block alive. Resources placed at overlapping
     * ranges alias: only one of them may hold defined contents at a time, and the
     * first use of each must discard (undefined layout) before writing.
     */
    class IGpuMemoryBlock : public DeviceObject {
    public:
        /**
         * Returns the usable size of the block in bytes.
         * @returns The result of GetSize.
         */
        MKT_NODISCARD virtual auto GetSize() const -> core::usize = 0;

        /**
         * Returns the resource category this block was created for.
         * @returns The result of GetMemoryClass.
         */
        MKT_NODISCARD virtual auto GetMemoryClass() const -> GpuMemoryClass = 0;

        ~IGpuMemoryBlock() override = default;
    };

    using GpuMemoryBlockHandle = core::Ref<IGpuMemoryBlock>;
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_GPU_MEMORY_HH
