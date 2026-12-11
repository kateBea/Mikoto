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

#include <cstring>

#include <Core/Exception.hh>

#include <Renderer/Rhi/D3D12/D3D12Buffer.hh>
#include <Renderer/Rhi/D3D12/D3D12Device.hh>
#include <Renderer/Rhi/D3D12/D3D12AccelerationStructure.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

namespace mikoto::renderer::d3d12 {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    static auto CheckRayTracingResult( HRESULT operationResult ) -> void {
        if ( FAILED( operationResult ) ) {
            MKT_THROW_RUNTIME_ERROR( "D3D12 ray-tracing operation failed." );
        }
    }

    static auto GetRayTracingDevice( renderer::rhi::IGpuDevice* device ) -> Microsoft::WRL::ComPtr<ID3D12Device5> {
        Microsoft::WRL::ComPtr<ID3D12Device5> rayTracingDevice{};
        CheckRayTracingResult( static_cast<Device*>( device )->GetDevice()->QueryInterface( IID_PPV_ARGS( &rayTracingDevice ) ) );
        return rayTracingDevice;
    }


    AccelerationStructure::AccelerationStructure( const renderer::rhi::AccelStructureCreateDescription& description )
        : mCreationDescription{ description } {
        mResourceType = renderer::rhi::ResourceType::eRayTracingAccelStruct;
    }

    AccelerationStructure::~AccelerationStructure() {
        Destroy();
    }

    auto AccelerationStructure::SetBuildRecorded( bool isBuildRecorded ) -> void {
        mIsBuildRecorded = isBuildRecorded;
    }

    auto AccelerationStructure::GetAddress() const -> renderer::rhi::DeviceAddress {
        return mAccelerationStructureBuffer ? mBuildDescription.DestAccelerationStructureData : 0;
    }

    auto AccelerationStructure::GetType() const -> renderer::rhi::AccelStructureType {
        return mCreationDescription.mType;
    }

    auto AccelerationStructure::GetInstanceDescriptions() const -> const eastl::vector<rhi::RayTracingInstance>& {
        return mCreationDescription.mInstances;
    }

    auto AccelerationStructure::GetVertexBuffer() const -> renderer::rhi::BufferHandle {
        return mCreationDescription.mVertices;
    }

    auto AccelerationStructure::GetIndexBuffer() const -> renderer::rhi::BufferHandle {
        return mCreationDescription.mIndices;
    }

    auto AccelerationStructure::GetAccelerationStructureBuffer() const -> rhi::BufferHandle {
        return mAccelerationStructureBuffer;
    }

    auto AccelerationStructure::GetBuildDescription() const -> const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC& {
        return mBuildDescription;
    }

    auto AccelerationStructure::IsBuildRecorded() const -> bool {
        return mIsBuildRecorded;
    }

    auto AccelerationStructure::Initialize() -> void {
        auto rayTracingDevice{ GetRayTracingDevice( mDevice ) };
        auto& buildInputs{ mBuildDescription.Inputs };

        buildInputs.Type = GetType() == renderer::rhi::AccelStructureType::eTopLevel ?
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL :
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;

        buildInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        buildInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

        if ( GetType() == renderer::rhi::AccelStructureType::eTopLevel ) {
            eastl::vector<D3D12_RAYTRACING_INSTANCE_DESC> instanceDescriptions{};

            for ( const auto& sourceInstance: mCreationDescription.mInstances ) {
                auto& instanceDescription{ instanceDescriptions.emplace_back() };
                std::memcpy( instanceDescription.Transform, sourceInstance.mTransform.data(), sizeof( instanceDescription.Transform ) );
                instanceDescription.InstanceID = sourceInstance.mInstanceID;
                instanceDescription.InstanceMask = sourceInstance.mMask;
                instanceDescription.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
                instanceDescription.AccelerationStructure = sourceInstance.mBottomLevel->GetAddress();
            }

            const auto instanceBufferSize{ instanceDescriptions.size() * sizeof( instanceDescriptions[0] ) };
            mInstanceDescriptionBuffer = mDevice->CreateBuffer( rhi::BufferCreateDescription{}
                .SetName( "TLAS Instances" )
                .SetByteSize( instanceBufferSize )
                .SetHeapType( rhi::HeapType::eUpload )
                .SetResourceType( rhi::ResourceType::eRawBuffer_SRV )
                .SetBufferUsage( rhi::BufferUsageFlagsBits::AccelStructureBuildInput ) );

            rhi::CommandListHandle uploadCommands{ mDevice->CreateCommandList( rhi::QueueType::eTransfer ) };
            uploadCommands->Write( mInstanceDescriptionBuffer.GetPtr(), instanceDescriptions.data(), instanceBufferSize );

            buildInputs.NumDescs = static_cast<UINT>( instanceDescriptions.size() );
            buildInputs.InstanceDescs = mInstanceDescriptionBuffer->GetGpuDeviceAddress();
        }
        else {
            mGeometryDescription.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
            mGeometryDescription.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;

            auto& triangleGeometry{ mGeometryDescription.Triangles };
            triangleGeometry.VertexBuffer.StartAddress = mCreationDescription.mVertices->GetGpuDeviceAddress() + mCreationDescription.mVertexOffset;
            triangleGeometry.VertexBuffer.StrideInBytes = mCreationDescription.mVertexStride;
            triangleGeometry.VertexCount = mCreationDescription.mVertexCount;
            triangleGeometry.IndexFormat = DXGI_FORMAT_R32_UINT;
            triangleGeometry.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
            triangleGeometry.IndexBuffer = mCreationDescription.mIndices->GetGpuDeviceAddress() + mCreationDescription.mIndexOffset;
            triangleGeometry.IndexCount = mCreationDescription.mIndexCount;

            buildInputs.NumDescs = 1;
            buildInputs.pGeometryDescs = &mGeometryDescription;
        }

        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo{};
        rayTracingDevice->GetRaytracingAccelerationStructurePrebuildInfo( &buildInputs, &prebuildInfo );

        if ( !prebuildInfo.ResultDataMaxSizeInBytes || !prebuildInfo.ScratchDataSizeInBytes ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid DXR acceleration-structure size." );
        }

        mAccelerationStructureBuffer = mDevice->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( "Acceleration Structure" )
            .SetByteSize( prebuildInfo.ResultDataMaxSizeInBytes )
            .SetResourceType( rhi::ResourceType::eRawBuffer_SRV )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::AccelStructureStorage ) );

        mBuildScratchBuffer = mDevice->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( "Acceleration Structure Scratch" )
            .SetByteSize( prebuildInfo.ScratchDataSizeInBytes )
            .SetResourceType( rhi::ResourceType::eRawBuffer_UAV )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::AccelStructureScratch ) );

        mBuildDescription.DestAccelerationStructureData = mAccelerationStructureBuffer->GetGpuDeviceAddress();
        mBuildDescription.ScratchAccelerationStructureData = mBuildScratchBuffer->GetGpuDeviceAddress();

        mIsAllocated = true;
    }

    auto AccelerationStructure::Destroy() -> void {
        mInstanceDescriptionBuffer.Reset();
        mBuildScratchBuffer.Reset();
        mAccelerationStructureBuffer.Reset();
        mIsBuildRecorded = false;
        mIsAllocated = false;
    }
}
#endif
