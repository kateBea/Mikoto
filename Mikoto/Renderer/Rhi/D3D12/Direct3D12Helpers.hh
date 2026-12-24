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

#ifndef MIKOTO_RENDERER_RHI_D3D12_DIRECT3_D12_HELPERS_HH
#define MIKOTO_RENDERER_RHI_D3D12_DIRECT3_D12_HELPERS_HH

#include <source_location>

#include <EASTL/functional.h>
#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>

#if defined(MIKOTO_PLATFORM_WINDOWS)

// For readability
#define MKT_D3D12_NO_FLAGS 0

// D3D12 extension library.
#include <Platform/Windows/Windows.hh>

#include <directx/d3d12.h>
#include <directx/d3dx12.h>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::renderer::d3d12 {

    using DescriptorIndex = core::u32;

    inline constexpr DescriptorIndex kInvalidDescriptorIndex{ ~0U };

    // https://gamedev.net/forums/topic/670668-d3d12-updating-constant-buffer-data/
    inline constexpr core::u32 kConstantBufferOffsetSizeAlignment{ 256 };

    /** Converts an RHI source/destination blend factor to the native API value. */
    MKT_NODISCARD auto GetBlendFactor( rhi::BlendFactor factor ) -> D3D12_BLEND;

    /** Converts an RHI color or alpha blend operation to the native API value. */
    MKT_NODISCARD auto GetBlendOp( rhi::BlendOperation operation ) -> D3D12_BLEND_OP;

    /** Converts writable R/G/B/A channels to the native color write mask. */
    MKT_NODISCARD auto GetColorWriteMask( rhi::ColorWriteMask writeMask ) -> UINT8;

    auto ThrowIfFailed( HRESULT hr, const std::source_location& location = std::source_location::current() ) -> void;
    auto ThrowIfFailed( HRESULT hr, rhi::IGpuDevice* gpuDevice, const std::source_location& location = std::source_location::current() ) -> void;

    /** Called before ThrowIfFailed throws because the device is gone. The device sets it. */
    using DeviceRemovedCallback = eastl::function<void( HRESULT result, const std::source_location& location )>;
    auto SetDeviceRemovedCallback( DeviceRemovedCallback callback ) -> void;

    MKT_NODISCARD auto IsDeviceRemoved( HRESULT result ) -> bool;

    MKT_NODISCARD auto GetResultLabel( HRESULT value ) -> eastl::string;

    MKT_NODISCARD auto GetQueueType( rhi::QueueType type ) -> D3D12_COMMAND_LIST_TYPE;

    MKT_NODISCARD auto GetShaderVisibility( rhi::ShaderFlags stage ) -> D3D12_SHADER_VISIBILITY;

    MKT_NODISCARD auto GetFormat( rhi::Format format ) -> DXGI_FORMAT;
    MKT_NODISCARD auto GetFillMode( rhi::PolygonMode type ) -> D3D12_FILL_MODE;
    MKT_NODISCARD auto GetCullMode( rhi::CullMode type ) -> D3D12_CULL_MODE;
    MKT_NODISCARD auto GetCompareOp( rhi::CompareOp op ) -> D3D12_COMPARISON_FUNC;
    MKT_NODISCARD auto GetTopologyType( rhi::PrimitiveTopology type ) -> D3D12_PRIMITIVE_TOPOLOGY_TYPE;
    MKT_NODISCARD auto GetCmdTopologyType( rhi::PrimitiveTopology type ) -> D3D_PRIMITIVE_TOPOLOGY;

    MKT_NODISCARD auto GetBytesPerPixel( rhi::Format type ) -> UINT;

    MKT_NODISCARD auto GetHeapTypeName( D3D12_DESCRIPTOR_HEAP_TYPE type ) -> eastl::string_view;

    MKT_NODISCARD auto GetAddressMode(rhi::SamplerWrapMode mode) -> D3D12_TEXTURE_ADDRESS_MODE;
    MKT_NODISCARD auto GetFilter(rhi::SamplerFilter minFilter, rhi::SamplerFilter magFilter, rhi::SamplerMipmapMode mode, rhi::CompareOp op) -> D3D12_FILTER;

    // https://microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html#equivalent-d3d12_barrier_sync-bit-for-each-d3d12_resource_states-bit
    MKT_NODISCARD auto GetBarrierSync( rhi::PipelineStageFlags flags ) -> D3D12_BARRIER_SYNC;
    MKT_NODISCARD auto GetBarrierLayout( rhi::TextureLayoutFlags layout ) -> D3D12_BARRIER_LAYOUT;
    MKT_NODISCARD auto GetBarrierAccess( rhi::BarrierAccessFlags accesses ) -> D3D12_BARRIER_ACCESS;

    MKT_NODISCARD auto GetHeapType( rhi::HeapType type ) -> D3D12_HEAP_TYPE;
    MKT_NODISCARD auto GetDescriptorHeapType( rhi::ResourceType type ) -> D3D12_DESCRIPTOR_HEAP_TYPE;
    MKT_NODISCARD auto GetDescriptorRangeType( rhi::ResourceType type ) -> D3D12_DESCRIPTOR_RANGE_TYPE;

    MKT_NODISCARD auto GetDimension( rhi::TextureDimension dimension ) -> D3D12_RESOURCE_DIMENSION;
    MKT_NODISCARD auto GetSampleCount( rhi::Multisampling multisampling ) -> UINT;
    MKT_NODISCARD auto GetResourceFlags( rhi::TextureUsageFlags flags ) -> D3D12_RESOURCE_FLAGS;

}// namespace mikoto::renderer::d3d12

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_DIRECT3_D12_HELPERS_HH

