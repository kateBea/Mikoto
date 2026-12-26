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

#include <EASTL/algorithm.h>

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

    // Upload buffers cannot be empty; a geometry with only special indices still has its indices.
    static constexpr usize kMinimumMicromapUploadBytes{ 16 };

    OpacityMicromap::OpacityMicromap( const OpacityMicromapCreateDescription& description )
        : mCreationDescription{ description } {
        mResourceType = ResourceType::eRayTracingAccelStruct;
    }

    OpacityMicromap::~OpacityMicromap() {
        Destroy();
    }

    auto OpacityMicromap::SetBuildRecorded( const bool isBuildRecorded ) -> void {
        mIsBuildRecorded = isBuildRecorded;
    }

    auto OpacityMicromap::IsBuildRecorded() const -> bool {
        return mIsBuildRecorded;
    }

    auto OpacityMicromap::GetArrayAddress() const -> D3D12_GPU_VIRTUAL_ADDRESS {
        return mArrayAddress;
    }

    auto OpacityMicromap::GetIndexAddress() const -> D3D12_GPU_VIRTUAL_ADDRESS {
        return mIndexAddress;
    }

    auto OpacityMicromap::GetStorageBuffer() const -> BufferHandle {
        return mStorageBuffer;
    }

    auto OpacityMicromap::GetBuildDescription() const -> const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC& {
        return mBuildDescription;
    }

    auto OpacityMicromap::Upload( const eastl::string_view name, const void* data, const usize size, const BufferUsageFlags usage ) -> BufferHandle {
        auto buffer{ mDevice->CreateBuffer( BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( eastl::max( size, kMinimumMicromapUploadBytes ) )
            .SetHeapType( HeapType::eUpload )
            .SetResourceType( ResourceType::eRawBuffer_SRV )
            .SetBufferUsage( usage ) ) };

        if ( size ) {
            CommandListHandle uploadCommands{ mDevice->CreateCommandList( QueueType::eTransfer ) };
            uploadCommands->Write( buffer.GetPtr(), data, size );
        }

        return buffer;
    }

    auto OpacityMicromap::Initialize() -> void {
        const auto& micromaps{ mCreationDescription.mMicromaps };
        const auto& indices{ mCreationDescription.mIndices };

        // Special indices are the same bits read as R32_UINT.
        mIndexBuffer = Upload( "Opacity Micromap Indices", indices.data(), indices.size() * sizeof( i32 ), BufferUsageFlagsBits::AccelStructureBuildInput );
        mIndexAddress = mIndexBuffer->GetGpuDeviceAddress();

        if ( micromaps.empty() ) {
            mIsBuildRecorded = true;
            mIsAllocated = true;
            return;
        }

        for ( const auto& micromap: micromaps ) {
            const auto format{ static_cast<D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT>( micromap.mFormat ) };
            auto entry{ eastl::find_if( mHistogram.begin(), mHistogram.end(), [&]( const D3D12_RAYTRACING_OPACITY_MICROMAP_HISTOGRAM_ENTRY& candidate ) {
                return candidate.SubdivisionLevel == micromap.mSubdivisionLevel && candidate.Format == format;
            } ) };

            if ( entry == mHistogram.end() ) {
                mHistogram.push_back( D3D12_RAYTRACING_OPACITY_MICROMAP_HISTOGRAM_ENTRY{ 0, micromap.mSubdivisionLevel, format } );
                entry = mHistogram.end() - 1;
            }

            ++entry->Count;
        }

        // OpacityMicromapTriangle has D3D12_RAYTRACING_OPACITY_MICROMAP_DESC's layout: offset, level, format.
        const auto& states{ mCreationDescription.mStates };
        mStateBuffer = Upload( "Opacity Micromap States", states.data(), states.size(), BufferUsageFlagsBits::None );
        mDescriptionBuffer = Upload( "Opacity Micromap Descriptions", micromaps.data(), micromaps.size() * sizeof( OpacityMicromapTriangle ), BufferUsageFlagsBits::None );

        mArrayDescription.NumOmmHistogramEntries = as<UINT>( mHistogram.size() );
        mArrayDescription.pOmmHistogram = mHistogram.data();
        mArrayDescription.InputBuffer = mStateBuffer->GetGpuDeviceAddress();
        mArrayDescription.PerOmmDescs = { mDescriptionBuffer->GetGpuDeviceAddress(), sizeof( D3D12_RAYTRACING_OPACITY_MICROMAP_DESC ) };

        auto& inputs{ mBuildDescription.Inputs };
        inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_OPACITY_MICROMAP_ARRAY;
        inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        inputs.NumDescs = 1;
        inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        inputs.pOpacityMicromapArrayDesc = &mArrayDescription;

        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo{};
        GetRayTracingDevice( mDevice )->GetRaytracingAccelerationStructurePrebuildInfo( &inputs, &prebuildInfo );

        if ( !prebuildInfo.ResultDataMaxSizeInBytes ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid DXR opacity micromap size." );
        }

        mStorageBuffer = mDevice->CreateBuffer( BufferCreateDescription{}
            .SetName( mCreationDescription.mName.empty() ? eastl::string_view{ "Opacity Micromap" } : eastl::string_view{ mCreationDescription.mName } )
            .SetByteSize( prebuildInfo.ResultDataMaxSizeInBytes )
            .SetResourceType( ResourceType::eRawBuffer_SRV )
            .SetBufferUsage( BufferUsageFlagsBits::AccelStructureStorage ) );

        mBuildScratchBuffer = mDevice->CreateBuffer( BufferCreateDescription{}
            .SetName( "Opacity Micromap Scratch" )
            .SetByteSize( eastl::max( usize{ prebuildInfo.ScratchDataSizeInBytes }, kMinimumMicromapUploadBytes ) )
            .SetResourceType( ResourceType::eRawBuffer_UAV )
            .SetBufferUsage( BufferUsageFlagsBits::AccelStructureScratch ) );

        mArrayAddress = mStorageBuffer->GetGpuDeviceAddress();
        mBuildDescription.DestAccelerationStructureData = mArrayAddress;
        mBuildDescription.ScratchAccelerationStructureData = mBuildScratchBuffer->GetGpuDeviceAddress();
        mIsAllocated = true;
    }

    auto OpacityMicromap::Destroy() -> void {
        mBuildScratchBuffer.Reset();
        mStorageBuffer.Reset();
        mDescriptionBuffer.Reset();
        mStateBuffer.Reset();
        mIndexBuffer.Reset();
        mIsAllocated = false;
    }

    auto AccelerationStructure::GetOpacityMicromap() -> OpacityMicromap* {
        return static_cast<OpacityMicromap*>( mCreationDescription.mOpacityMicromap.GetPtr() );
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

    auto AccelerationStructure::GetUpdate() const -> rhi::AccelStructureUpdate {
        return mCreationDescription.mUpdate;
    }

    auto AccelerationStructure::GetScratchSize( const bool isRefit ) const -> core::u64 {
        return isRefit ? mRefitScratchSize : mBuildScratchSize;
    }

    auto AccelerationStructure::IsBuildRecorded() const -> bool {
        return mIsBuildRecorded;
    }

    static auto GetInstanceFlags( const rhi::RayTracingInstance& instance ) -> UINT {
        // A triangle's front is the side its corners run counterclockwise on in a right-handed frame,
        // the API's default. Micromaps still drop what they call clear.
        UINT flags{ D3D12_RAYTRACING_INSTANCE_FLAG_NONE };
        flags |= instance.mIsDoubleSided ? D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE : 0;
        flags |= instance.mIsOpaque ? 0 : D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE;
        return flags;
    }

    auto AccelerationStructure::Initialize() -> void {
        const auto createStorage{ [this]( const core::u64 size ) {
            mAccelerationStructureBuffer = mDevice->CreateBuffer( rhi::BufferCreateDescription{}
                .SetName( "Acceleration Structure" )
                .SetByteSize( size )
                .SetResourceType( rhi::ResourceType::eRawBuffer_SRV )
                .SetBufferUsage( rhi::BufferUsageFlagsBits::AccelStructureStorage ) );
            mBuildDescription.DestAccelerationStructureData = mAccelerationStructureBuffer->GetGpuDeviceAddress();
            mIsAllocated = true;
        } };

        // A compacted copy is filled from another structure.
        if ( mCreationDescription.mCompactedSize != 0 ) {
            createStorage( mCreationDescription.mCompactedSize );
            return;
        }

        auto rayTracingDevice{ GetRayTracingDevice( mDevice ) };
        auto& buildInputs{ mBuildDescription.Inputs };

        buildInputs.Type = GetType() == renderer::rhi::AccelStructureType::eTopLevel ?
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL :
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;

        buildInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        buildInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

        if ( GetType() == rhi::AccelStructureType::eBottomLevel ) {
            buildInputs.Flags |= mCreationDescription.mUpdate == rhi::AccelStructureUpdate::eRefit
                ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION;
        }

        if ( GetType() == renderer::rhi::AccelStructureType::eTopLevel ) {
            eastl::vector<D3D12_RAYTRACING_INSTANCE_DESC> instanceDescriptions{};

            for ( const auto& sourceInstance: mCreationDescription.mInstances ) {
                auto& instanceDescription{ instanceDescriptions.emplace_back() };
                std::memcpy( instanceDescription.Transform, sourceInstance.mTransform.data(), sizeof( instanceDescription.Transform ) );
                instanceDescription.InstanceID = sourceInstance.mInstanceID;
                instanceDescription.InstanceMask = sourceInstance.mMask;
                instanceDescription.Flags = GetInstanceFlags( sourceInstance );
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

            // A micromap decides each micro-triangle's opacity; it only drops micro-triangles no
            // hit could be accepted on ( OpacityMicromapBaker ), so the rest stay opaque. The
            // geometry keeps its opaque flag: where a pipeline does not allow micromaps they are
            // ignored and the triangles trace as before.
            if ( const auto* micromap{ GetOpacityMicromap() } ) {
                mMicromapTriangles = triangleGeometry;
                mMicromapLink.OpacityMicromapIndexBuffer = { micromap->GetIndexAddress(), sizeof( i32 ) };
                mMicromapLink.OpacityMicromapIndexFormat = DXGI_FORMAT_R32_UINT;
                mMicromapLink.OpacityMicromapBaseLocation = 0;
                mMicromapLink.OpacityMicromapArray = micromap->GetArrayAddress();
                mGeometryDescription.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_OMM_TRIANGLES;
                mGeometryDescription.OmmTriangles = { &mMicromapTriangles, &mMicromapLink };
            }

            buildInputs.NumDescs = 1;
            buildInputs.pGeometryDescs = &mGeometryDescription;
        }

        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo{};
        rayTracingDevice->GetRaytracingAccelerationStructurePrebuildInfo( &buildInputs, &prebuildInfo );

        if ( !prebuildInfo.ResultDataMaxSizeInBytes || !prebuildInfo.ScratchDataSizeInBytes ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid DXR acceleration-structure size." );
        }

        // Scratch memory is needed only while building: the command list brings it.
        mBuildScratchSize = prebuildInfo.ScratchDataSizeInBytes;
        mRefitScratchSize = prebuildInfo.UpdateScratchDataSizeInBytes;
        createStorage( prebuildInfo.ResultDataMaxSizeInBytes );
    }

    auto AccelerationStructure::Destroy() -> void {
        mInstanceDescriptionBuffer.Reset();
        mAccelerationStructureBuffer.Reset();
        mIsBuildRecorded = false;
        mIsAllocated = false;
    }
}
#endif
