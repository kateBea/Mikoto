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
#include <Core/Types.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Assert.hh>

#include <Rhi/Buffer.hh>
#include <Rhi/Types.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

// D3D12 extension library.
#include <Platform/Windows/Windows.hh>

#include <directx/d3d12.h>
#include <directx/d3dx12.h>
#include <dxgi1_6.h>
#include <dxgidebug.h>
#include <wrl.h>

#include <Rhi/D3D12/D3D12Buffer.hh>
#include <Rhi/D3D12/D3D12Device.hh>
#include <Rhi/D3D12/D3D12MemoryAllocator.hh>
#include <Rhi/D3D12/Direct3D12Helpers.hh>

namespace mikoto::rhi::d3d12 {

    using namespace mikoto::core;

    Buffer::Buffer( const rhi::BufferCreateDescription& createInfo, DeviceResources& resources )
        : mElementCount{ createInfo.mElementCount },
          mElementSize{ createInfo.mElementSize },
          mDataType{ createInfo.mDataType },
          mUsage{ createInfo.mUsageFlags },
          mIsVolatile{ createInfo.mIsVolatile },
          mMaxVersions{ createInfo.mMaxVersions },
          mFormat{ createInfo.mFormat },
          mResources{ MKT_ADDRESSOF( resources ) } {
        mHeapType = createInfo.mHeapType;
        mResourceType = createInfo.mResourceType;
    }

    auto Buffer::PersistentMap() -> void* {
        MKT_BEGIN_PROFILER();
        auto allocator{ core::checked_cast<Device*>( mDevice )->GetAllocator() };
        mMappedAddress = allocator->MapBuffer( mAllocation );

        return mMappedAddress;
    }

    auto Buffer::PersistentUnmap() -> void {
        MKT_BEGIN_PROFILER();
        auto allocator{ core::checked_cast<Device*>( mDevice )->GetAllocator() };
        allocator->UnmapBuffer( mAllocation );

        mMappedAddress = nullptr;
    }

    auto Buffer::SetDebugName( eastl::string_view name ) -> void {
        MKT_BEGIN_PROFILER();

        if ( name.empty() ) {
            return;
        }

        mDebugName = name;
        mAllocation.mResource->SetName( string::ToWide( name ).c_str() );
        mMemoryRecord.SetName( mDebugName );
    }

    auto Buffer::GetGpuDeviceAddress() -> rhi::DeviceAddress {
        MKT_BEGIN_PROFILER();
        return ( rhi::DeviceAddress )mAllocation.mResource->GetGPUVirtualAddress();
    }

    auto Buffer::GetShaderDeviceAddress() -> rhi::DeviceAddress {
        if ( mSrvDescriptorIndex == kInvalidDescriptorIndex ) {
            MKT_THROW_RUNTIME_ERROR( "D3D12 buffer has no shader descriptor." );
        }

        if ( GetSizeBytes() > ( core::u64{ 1 } << 32 ) ) {
            MKT_THROW_RUNTIME_ERROR( "D3D12 shader buffer references support at most 4 GiB per buffer." );
        }

        return ( static_cast<core::u64>( mSrvDescriptorIndex ) + 1 ) << 32;
    }

    auto Buffer::GetNativeHandle( rhi::ObjectType type ) -> rhi::Object {
        MKT_BEGIN_PROFILER();
        return rhi::IBuffer::GetNativeHandle( type );
    }

    auto Buffer::GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object {
        MKT_BEGIN_PROFILER();
        return rhi::IBuffer::GetNativeHandle( type );
    }

    auto Buffer::IsMapped() const -> bool {
        MKT_BEGIN_PROFILER();
        return mMappedAddress != nullptr;
    }

    auto Buffer::GetMappedAddress() -> void* {
        MKT_BEGIN_PROFILER();
        return mMappedAddress;
    }

    auto Buffer::GetMappedAddress() const -> const void* {
        MKT_BEGIN_PROFILER();
        return mMappedAddress;
    }

    auto Buffer::GetResourceIndex() const -> DescriptorIndex {
        MKT_BEGIN_PROFILER();
        return mShaderResourceIndex;
    }

    auto Buffer::CreateCBV( core::usize descriptor, rhi::BufferRange range, rhi::Format format ) const -> void {
        MKT_BEGIN_PROFILER();
        Device* device{ core::checked_cast<Device*>( mDevice ) };
        ID3D12Device2* d3d12Device{ device->GetDevice() };

        range.Validate( GetSizeBytes() );

        D3D12_CONSTANT_BUFFER_VIEW_DESC viewDesc{};
        viewDesc.BufferLocation = mAllocation.mResource->GetGPUVirtualAddress() + range.mByteOffset;
        viewDesc.SizeInBytes = core::align( core::as<UINT>( range.mByteSize ), kConstantBufferOffsetSizeAlignment );
        d3d12Device->CreateConstantBufferView( MKT_ADDRESSOF( viewDesc ), { descriptor } );
    }

    auto Buffer::CreateSRV( core::usize descriptor, rhi::BufferRange range, rhi::ResourceType resourceType, rhi::Format format ) const -> void {
        MKT_BEGIN_PROFILER();
        Device* device{ core::checked_cast<Device*>( mDevice ) };
        ID3D12Device2* d3d12Device{ device->GetDevice() };

        D3D12_SHADER_RESOURCE_VIEW_DESC viewDesc{};
        viewDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        viewDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;

        rhi::Format formatToUse{ mFormat };

        if ( format != rhi::Format::eUnknown ) {
            formatToUse = format;
        }

        rhi::ResourceType resourceTypeToUse{ mResourceType };

        if ( resourceType != rhi::ResourceType::eInvalid ) {
            resourceTypeToUse = resourceType;
        }

        range.Validate( GetSizeBytes() );

        switch ( resourceTypeToUse ) {
            case rhi::ResourceType::eStructuredBuffer_SRV:
                MKT_ASSERT( mElementSize != 0, "Structured buffer requires element size" );
                viewDesc.Format = DXGI_FORMAT_UNKNOWN;
                viewDesc.Buffer.FirstElement = range.mByteOffset / mElementSize;
                viewDesc.Buffer.NumElements = core::as<UINT>( range.mByteSize / mElementSize );
                viewDesc.Buffer.StructureByteStride = mElementSize;
                break;

            case rhi::ResourceType::eRawBuffer_SRV:
                viewDesc.Format = DXGI_FORMAT_R32_TYPELESS;
                viewDesc.Buffer.FirstElement = range.mByteOffset / 4;
                viewDesc.Buffer.NumElements = core::as<UINT>( range.mByteSize / 4 );
                viewDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
                break;

            case rhi::ResourceType::eTypedBuffer_SRV: {
                MKT_ASSERT( formatToUse != rhi::Format::eUnknown, "Typed buffer needs a valid format" );
                const rhi::FormatInfo& formatInfo{ rhi::GetFormatInfo( formatToUse ) };

                viewDesc.Format = d3d12::GetFormat( formatToUse );
                viewDesc.Buffer.FirstElement = range.mByteOffset / formatInfo.mBytesPerBlock;
                viewDesc.Buffer.NumElements = core::as<UINT>( range.mByteSize / formatInfo.mBytesPerBlock );
                break;
            }

            default:
                return;
        }

        d3d12Device->CreateShaderResourceView( mAllocation.mResource.Get(), &viewDesc, { descriptor } );
    }

    auto Buffer::CreateUAV( core::usize descriptor, rhi::BufferRange range, rhi::ResourceType resourceType, rhi::Format format ) const -> void {
        MKT_BEGIN_PROFILER();
        Device* device{ core::checked_cast<Device*>( mDevice ) };
        ID3D12Device2* d3d12Device{ device->GetDevice() };

        D3D12_UNORDERED_ACCESS_VIEW_DESC viewDesc{};
        viewDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;

        rhi::Format formatToUse{ mFormat };

        if ( format != rhi::Format::eUnknown ) {
            formatToUse = format;
        }

        rhi::ResourceType resourceTypeToUse{ mResourceType };

        if ( resourceType != rhi::ResourceType::eInvalid ) {
            resourceTypeToUse = resourceType;
        }

        range.Validate( GetSizeBytes() );

        switch ( resourceTypeToUse ) {
            case rhi::ResourceType::eStructuredBuffer_UAV:
                MKT_ASSERT( mElementSize != 0, "Structured buffer requires element size" );

                viewDesc.Format = DXGI_FORMAT_UNKNOWN;
                viewDesc.Buffer.FirstElement = range.mByteOffset / mElementSize;
                viewDesc.Buffer.NumElements = core::as<UINT>( range.mByteSize / mElementSize );
                viewDesc.Buffer.StructureByteStride = mElementSize;
                break;

            case rhi::ResourceType::eRawBuffer_UAV:
                viewDesc.Format = DXGI_FORMAT_R32_TYPELESS;
                viewDesc.Buffer.FirstElement = range.mByteOffset / 4;
                viewDesc.Buffer.NumElements = core::as<UINT>( range.mByteSize / 4 );
                viewDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
                break;

            case rhi::ResourceType::eTypedBuffer_UAV: {
                MKT_ASSERT( formatToUse != rhi::Format::eUnknown, "Typed buffer needs a valid format" );
                const rhi::FormatInfo& formatInfo{ rhi::GetFormatInfo( formatToUse ) };

                viewDesc.Format = d3d12::GetFormat( formatToUse );
                viewDesc.Buffer.FirstElement = range.mByteOffset / formatInfo.mBytesPerBlock;
                viewDesc.Buffer.NumElements = ( UINT )( range.mByteSize / formatInfo.mBytesPerBlock );
                break;
            }

            default:
                return;
        }

        d3d12Device->CreateUnorderedAccessView( mAllocation.mResource.Get(), nullptr, &viewDesc, { descriptor } );
    }

    auto Buffer::CreateNullSRV( core::usize descriptor, rhi::Format format, ID3D12Device2* device ) -> void {
        MKT_BEGIN_PROFILER();
        const DXGI_FORMAT d3d12Format{ d3d12::GetFormat( format == rhi::Format::eUnknown ? rhi::Format::eR32_UINT : format ) };

        D3D12_SHADER_RESOURCE_VIEW_DESC viewDesc{};
        viewDesc.Format = d3d12Format;
        viewDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        viewDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        device->CreateShaderResourceView( nullptr, &viewDesc, { descriptor } );
    }

    auto Buffer::CreateNullUAV( core::usize descriptor, rhi::Format format, ID3D12Device2* device ) -> void {
        MKT_BEGIN_PROFILER();
        const DXGI_FORMAT d3d12Format{ d3d12::GetFormat( format == rhi::Format::eUnknown ? rhi::Format::eR32_UINT : format ) };

        D3D12_UNORDERED_ACCESS_VIEW_DESC viewDesc{};
        viewDesc.Format = d3d12Format;
        viewDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        device->CreateUnorderedAccessView( nullptr, nullptr, &viewDesc, { descriptor } );
    }

    Buffer::operator ID3D12Resource*() const {
        MKT_BEGIN_PROFILER();
        return mAllocation.mResource.Get();
    }

    Buffer::~Buffer() {
        MKT_BEGIN_PROFILER();

        if ( mAllocation.mAllocation ) {
            Destroy();
        }
    }

    auto Buffer::Destroy() -> void {
        MKT_BEGIN_PROFILER();

        if ( mSrvDescriptorIndex != kInvalidDescriptorIndex ) {
            mResources->mResourceDescriptorHeap->Release( mSrvDescriptorIndex, 2 );
            mSrvDescriptorIndex = kInvalidDescriptorIndex;
        }

        if ( mMappedAddress ) {
            PersistentUnmap();
        }

        core::checked_cast<Device*>( mDevice )->GetAllocator()->FreeBuffer( mAllocation );
        mMemoryRecord.Clear();
        mIsAllocated = false;
    }

    auto Buffer::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        Device* device{ core::checked_cast<Device*>( mDevice ) };

        // https://logins.github.io/graphics/2020/07/31/DX12ResourceHandling.html
        // We can also use D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT constant
        // instead of specifying buffer and base textures alignment size for the
        // functions that require it and D3D12_DEFAULT_MSAA_RESOURCE_PLACEMENT_ALIGNMENT
        // for MSAA textures, but we can also set the field to 0, and that will
        // be automatically resolved by the SDK depending on the resource.
        // Still those values represent the minimum size for a resource heap memory allocation.

        // Allocate buffer memory
        mAllocation.mDesc = CD3DX12_RESOURCE_DESC::Buffer( mElementCount == 0 ? mElementSize : mElementSize * mElementCount );

        if ( ( mHeapType == rhi::HeapType::eDeviceLocal &&
                 ( mUsage.Has( rhi::BufferUsageFlagsBits::Structured ) ||
                     mUsage.Has( rhi::BufferUsageFlagsBits::AccelStructureStorage ) ||
                     mUsage.Has( rhi::BufferUsageFlagsBits::AccelStructureScratch ) ) ) ||
             mResourceType == rhi::ResourceType::eRawBuffer_UAV ||
             mResourceType == rhi::ResourceType::eTypedBuffer_UAV ||
             mResourceType == rhi::ResourceType::eStructuredBuffer_UAV ) {
            mAllocation.mDesc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        }

        // Constant buffer needs to be 256 bytes at least
        if ( mResourceType == rhi::ResourceType::eConstantBuffer ) {
            mAllocation.mDesc.Width = core::align( mAllocation.mDesc.Width, static_cast<core::u64>( d3d12::kConstantBufferOffsetSizeAlignment ) );
        }

        mAllocation.mAllocDesc.HeapType = d3d12::GetHeapType( mHeapType );
        mAllocation.mAllocDesc.ExtraHeapFlags |= D3D12_HEAP_FLAG_CREATE_NOT_ZEROED;

        if ( mHeapType == rhi::HeapType::eUpload && mUsage.Has( rhi::BufferUsageFlagsBits::VideoDecodeSource ) ) {
            mAllocation.mAllocDesc.CustomPool = device->GetAllocator()->GetVideoBitstreamPool();
        }

        // Enhanced barriers identify DXR result storage by resource flag rather
        // than a permanent legacy RAYTRACING_ACCELERATION_STRUCTURE state.
        // https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_resource_flags
        if ( mUsage.Has( rhi::BufferUsageFlagsBits::AccelStructureStorage ) ) {
            mAllocation.mDesc.Flags |= D3D12_RESOURCE_FLAG_RAYTRACING_ACCELERATION_STRUCTURE;
        }

        auto* allocator{ device->GetAllocator() };
        ThrowIfFailed( allocator->AllocateBuffer( mAllocation ) );

        if ( mHeapType == rhi::HeapType::eDeviceLocal ) {
            mMemoryRecord.Set( mDebugName, mAllocation.mAllocation->GetSize() );
        }

        if ( mHeapType != rhi::HeapType::eReadback && !mUsage.Has( rhi::BufferUsageFlagsBits::AccelStructureStorage ) ) {
            // Paired raw views give shader references a stable read/write identity.
            mSrvDescriptorIndex = mResources->mResourceDescriptorHeap->Allocate( 2 );
            auto cpu{ mResources->mResourceDescriptorHeap->GetCpuHandle( mSrvDescriptorIndex ) };
            CreateSRV( cpu.ptr, {}, rhi::ResourceType::eRawBuffer_SRV );

            if ( mAllocation.mDesc.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS ) {
                cpu = mResources->mResourceDescriptorHeap->GetCpuHandle( mSrvDescriptorIndex + 1 );
                CreateUAV( cpu.ptr, {}, rhi::ResourceType::eRawBuffer_UAV );
            }
        }

        mIsAllocated = true;
    }

    auto Buffer::GetUsage() const -> rhi::BufferUsageFlags {
        return mUsage;
    }

    auto Buffer::GetDataType() const -> rhi::BufferDataType {
        return mDataType;
    }

    auto Buffer::GetSizeBytes() const -> core::usize {
        return mElementCount == 0 ? mElementSize : mElementCount * mElementSize;
    }

    auto Buffer::GetFormat() const -> rhi::Format {
        return mFormat;
    }

    auto Buffer::GetCount() const -> core::usize {
        return mElementCount == 0 ? rhi::InferElementCount( mFormat, mElementSize ) : mElementCount;
    }
}
#endif
