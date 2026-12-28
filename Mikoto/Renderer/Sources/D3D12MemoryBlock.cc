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

#include <Core/Core.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <D3D12MemAlloc.h>
#include <directx/d3d12.h>

#include <Logging/Logger.hh>

#include <Renderer/Rhi/D3D12/D3D12Device.hh>
#include <Renderer/Rhi/D3D12/D3D12MemoryAllocator.hh>
#include <Renderer/Rhi/D3D12/D3D12MemoryBlock.hh>
#include <Renderer/Rhi/D3D12/Direct3D12Helpers.hh>

namespace mikoto::renderer::d3d12 {

    // D3D12MA requires heap sizes in multiples of 64 KiB.
    static constexpr core::usize kHeapSizeGranularity{ D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT };

    static auto GetHeapFlags( rhi::GpuMemoryClass memoryClass ) -> D3D12_HEAP_FLAGS {
        // Valid on every resource heap tier, so tier 1 needs no special case.
        switch ( memoryClass ) {
            case rhi::GpuMemoryClass::eBuffers:
                return D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
            case rhi::GpuMemoryClass::eRenderTargets:
                return D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES;
            case rhi::GpuMemoryClass::eTextures:
                return D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
        }

        return D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
    }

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

        // Placed resources need an explicit ID3D12Heap, so the block must not be committed.
        D3D12MA::ALLOCATION_DESC allocationDesc{};
        allocationDesc.HeapType = D3D12_HEAP_TYPE_DEFAULT;
        allocationDesc.ExtraHeapFlags = GetHeapFlags( mDescription.mClass ) | D3D12_HEAP_FLAG_CREATE_NOT_ZEROED;

        mDescription.mSize = core::align( mDescription.mSize, kHeapSizeGranularity );
        mDescription.mAlignment = mDescription.mAlignment > kHeapSizeGranularity
                                      ? D3D12_DEFAULT_MSAA_RESOURCE_PLACEMENT_ALIGNMENT
                                      : kHeapSizeGranularity;

        const D3D12_RESOURCE_ALLOCATION_INFO allocationInfo{
            .SizeInBytes = mDescription.mSize,
            .Alignment = mDescription.mAlignment,
        };

        auto* allocator{ core::checked_cast<Device*>( mDevice )->GetAllocator() };
        const auto result{ allocator->AllocateMemory( allocationDesc, allocationInfo, &mAllocation ) };

        if ( result == E_OUTOFMEMORY ) {
            MKT_CORE_LOGGER_WARN( "The graphics card has no {} MiB in one piece for '{}'.", mDescription.mSize >> 20u, mDebugName );
            return;
        }

        ThrowIfFailed( result );

        if ( !mDebugName.empty() ) {
            mAllocation->SetName( string::ToWide( mDebugName ).c_str() );
        }

        mMemoryRecord.Set( mDebugName, mDescription.mSize );

        mIsAllocated = true;
    }

    auto MemoryBlock::Destroy() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsAllocated ) {
            return;
        }

        if ( mAllocation ) {
            mAllocation->Release();
            mAllocation = nullptr;
        }

        mMemoryRecord.Clear();
        mIsAllocated = false;
    }

    auto MemoryBlock::GetSize() const -> core::usize {
        return mDescription.mSize;
    }

    auto MemoryBlock::GetMemoryClass() const -> rhi::GpuMemoryClass {
        return mDescription.mClass;
    }

    auto MemoryBlock::GetAllocation() const -> D3D12MA::Allocation* {
        return mAllocation;
    }
}// namespace mikoto::renderer::d3d12

#endif
