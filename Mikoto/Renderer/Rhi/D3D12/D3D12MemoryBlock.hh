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

#ifndef MIKOTO_RENDERER_RHI_D3D12_D3D12_MEMORY_BLOCK_HH
#define MIKOTO_RENDERER_RHI_D3D12_D3D12_MEMORY_BLOCK_HH

#include <Core/Core.hh>
#include <Core/Platform.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/GpuMemory.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <D3D12MemAlloc.h>
#include <directx/d3d12.h>

namespace mikoto::renderer::d3d12 {

    /** Heap memory from D3D12MA that placed textures alias. */
    class MemoryBlock final : public rhi::IGpuMemoryBlock {
    public:
        explicit MemoryBlock( const rhi::GpuMemoryBlockDescription& description );

        MKT_NODISCARD auto GetSize() const -> core::usize override;
        MKT_NODISCARD auto GetAllocation() const -> D3D12MA::Allocation*;
        MKT_NODISCARD auto GetMemoryClass() const -> rhi::GpuMemoryClass override;

        ~MemoryBlock() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        rhi::GpuMemoryBlockDescription mDescription{};
        D3D12MA::Allocation* mAllocation{};
    };
}// namespace mikoto::renderer::d3d12

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_MEMORY_BLOCK_HH
