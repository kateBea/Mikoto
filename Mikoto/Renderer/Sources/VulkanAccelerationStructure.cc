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

#include <Renderer/Rhi/Vulkan/VulkanDevice.hh>
#include <Renderer/Rhi/Vulkan/VulkanAccelerationStructure.hh>

namespace mikoto::renderer::vulkan {
    using namespace core;
    using namespace rhi;


    // Of partitioned scenes and their scratch memory; what clusters need, the device says.
    static constexpr VkDeviceSize kPlainStructureAlignment{ 256 };

    static auto CheckRayTracingResult( VkResult operationResult ) -> void {
        if ( operationResult != VK_SUCCESS ) {
            MKT_THROW_RUNTIME_ERROR( "Vulkan ray-tracing operation failed." );
        }
    }

    AccelerationStructure::AccelerationStructure( const renderer::rhi::AccelStructureCreateDescription &description )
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
        return mDeviceAddress;
    }

    auto AccelerationStructure::GetType() const -> renderer::rhi::AccelStructureType {
        return mCreationDescription.mType;
    }

    auto AccelerationStructure::GetHandle() const -> VkAccelerationStructureKHR {
        return mAccelerationStructure;
    }

    auto AccelerationStructure::GetInstanceDescriptions() const -> const eastl::vector<rhi::RayTracingInstance>& {
        return mCreationDescription.mInstances;
    }

    auto AccelerationStructure::GetVertexBuffer() const -> rhi::BufferHandle {
        return mCreationDescription.mVertices;
    }

    auto AccelerationStructure::GetIndexBuffer() const -> rhi::BufferHandle {
        return mCreationDescription.mIndices;
    }

    auto AccelerationStructure::GetOpacityMicromap() -> OpacityMicromap * {
        return static_cast<OpacityMicromap *>( mCreationDescription.mOpacityMicromap.GetPtr() );
    }

    auto AccelerationStructure::GetBuildGeometryInfo() const -> const VkAccelerationStructureBuildGeometryInfoKHR& {
        return mBuildGeometryInfo;
    }

    auto AccelerationStructure::GetBuildRangeInfo() const -> const VkAccelerationStructureBuildRangeInfoKHR& {
        return mBuildRangeInfo;
    }

    auto AccelerationStructure::HoldBottomLevels( const eastl::span<const rhi::PartitionedInstance> instances ) -> void {
        mBottomLevels.resize( mCreationDescription.mPartitions.mInstances );

        for ( const auto &place: instances ) {
            mBottomLevels[place.mIndex] = place.mInstance.mBottomLevel;
        }
    }

    auto AccelerationStructure::GetPartitions() const -> const rhi::PartitionCapacity& {
        return mCreationDescription.mPartitions;
    }

    auto AccelerationStructure::GetClusters() const -> const eastl::vector<rhi::DeviceAddress>& {
        return mCreationDescription.mClusters;
    }

    auto AccelerationStructure::GetUpdate() const -> rhi::AccelStructureUpdate {
        return mCreationDescription.mUpdate;
    }

    auto AccelerationStructure::GetScratchSize( const bool isRefit ) const -> VkDeviceSize {
        return isRefit ? mRefitScratchSize : mBuildScratchSize;
    }

    auto AccelerationStructure::GetBuildScratchAlignment() const -> VkDeviceSize {
        return mBuildScratchAlignment;
    }

    auto AccelerationStructure::IsBuildRecorded() const -> bool {
        return mIsBuildRecorded;
    }

    auto AccelerationStructure::Initialize() -> void {
        if ( GetType() == rhi::AccelStructureType::eClusters || GetType() == rhi::AccelStructureType::ePartitions ) {
            CreateClusterStorage();
            mIsAllocated = true;
            return;
        }

        // A compacted copy is filled from another structure.
        if ( mCreationDescription.mCompactedSize == 0 ) {
            PrepareGeometry();
        }

        CreateStorage();

        mIsAllocated = true;
    }

    static auto GetInstanceFlags( const rhi::RayTracingInstance &instance ) -> VkGeometryInstanceFlagsKHR {
        // A triangle's front is the side its corners run counterclockwise on in a right-handed frame,
        // the API's default. Micromaps still drop what they call clear.
        VkGeometryInstanceFlagsKHR flags{};
        flags |= instance.mIsDoubleSided ? VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR : 0;
        flags |= instance.mIsOpaque ? 0 : VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR;
        return flags;
    }

    auto AccelerationStructure::PrepareGeometry() -> void {
        const bool isTopLevel{ GetType() == renderer::rhi::AccelStructureType::eTopLevel };
        mGeometryDescription.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        mGeometryDescription.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
        mGeometryDescription.geometryType = isTopLevel ? VK_GEOMETRY_TYPE_INSTANCES_KHR : VK_GEOMETRY_TYPE_TRIANGLES_KHR;

        if ( isTopLevel ) {
            eastl::vector<VkAccelerationStructureInstanceKHR> instanceDescriptions{};

            for ( const auto &sourceInstance: mCreationDescription.mInstances ) {
                auto &instanceDescription{ instanceDescriptions.emplace_back() };
                std::memcpy( &instanceDescription.transform, sourceInstance.mTransform.data(), sizeof( instanceDescription.transform ) );
                instanceDescription.instanceCustomIndex = sourceInstance.mInstanceID;
                instanceDescription.mask = sourceInstance.mMask;
                instanceDescription.flags = GetInstanceFlags( sourceInstance );
                instanceDescription.accelerationStructureReference = sourceInstance.mBottomLevel ? sourceInstance.mBottomLevel->GetAddress() : 0;
            }

            const auto instanceBufferSize{ instanceDescriptions.size() * sizeof( instanceDescriptions[0] ) };
            mInstanceDescriptionBuffer = mDevice->CreateBuffer( rhi::BufferCreateDescription{}
                .SetName( "TLAS Instances" )
                .SetByteSize( instanceBufferSize )
                .SetHeapType( rhi::HeapType::eUpload )
                .SetResourceType( rhi::ResourceType::eRawBuffer_SRV )
                .SetBufferUsage( rhi::BufferUsageFlagsBits::AccelStructureBuildInput ) );

            auto uploadCommands{ mDevice->CreateCommandList( rhi::QueueType::eTransfer ) };
            uploadCommands->Write( mInstanceDescriptionBuffer.GetPtr(), instanceDescriptions.data(), instanceBufferSize );

            mGeometryDescription.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
            mGeometryDescription.geometry.instances.data.deviceAddress = mInstanceDescriptionBuffer->GetGpuDeviceAddress();

            mBuildRangeInfo.primitiveCount = static_cast<core::u32>( instanceDescriptions.size() );
        }
        else if ( mCreationDescription.mIsTubes ) {
            const auto vertices{ mCreationDescription.mVertices->GetGpuDeviceAddress() + mCreationDescription.mVertexOffset };

            // Each index names the first of two vertices in a row. A tube whose index follows the last one's shares that end with it.
            mTubes = VkAccelerationStructureGeometryLinearSweptSpheresDataNV{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_LINEAR_SWEPT_SPHERES_DATA_NV };
            mTubes.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            mTubes.vertexData.deviceAddress = vertices;
            mTubes.vertexStride = mCreationDescription.mVertexStride;
            mTubes.radiusFormat = VK_FORMAT_R32_SFLOAT;
            mTubes.radiusData.deviceAddress = vertices + 3 * sizeof( core::f32 );
            mTubes.radiusStride = mCreationDescription.mVertexStride;
            mTubes.indexType = VK_INDEX_TYPE_UINT32;
            mTubes.indexData.deviceAddress = mCreationDescription.mIndices->GetGpuDeviceAddress() + mCreationDescription.mIndexOffset;
            mTubes.indexStride = 3 * sizeof( core::u32 );
            mTubes.indexingMode = VK_RAY_TRACING_LSS_INDEXING_MODE_SUCCESSIVE_NV;
            mTubes.endCapsMode = VK_RAY_TRACING_LSS_PRIMITIVE_END_CAPS_MODE_CHAINED_NV;

            mGeometryDescription.geometryType = VK_GEOMETRY_TYPE_LINEAR_SWEPT_SPHERES_NV;
            mGeometryDescription.pNext = &mTubes;
            mBuildRangeInfo.primitiveCount = mCreationDescription.mIndexCount / 3;
        }
        else {
            auto &triangleGeometry{ mGeometryDescription.geometry.triangles };

            triangleGeometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            triangleGeometry.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;

            triangleGeometry.vertexData.deviceAddress = mCreationDescription.mVertices->GetGpuDeviceAddress() + mCreationDescription.mVertexOffset;
            triangleGeometry.vertexStride = mCreationDescription.mVertexStride;
            triangleGeometry.maxVertex = mCreationDescription.mVertexCount - 1;

            triangleGeometry.indexType = VK_INDEX_TYPE_UINT32;

            triangleGeometry.indexData.deviceAddress = mCreationDescription.mIndices->GetGpuDeviceAddress() + mCreationDescription.mIndexOffset;
            mBuildRangeInfo.primitiveCount = mCreationDescription.mIndexCount / 3;

            // A micromap decides each micro-triangle's opacity in place of the opaque flag. It
            // only drops micro-triangles no hit could be accepted on ( OpacityMicromapBaker ), so
            // the rest stay opaque, as every triangle was before.
            if ( const auto *micromap{ GetOpacityMicromap() } ) {
                const auto &usage{ micromap->GetTriangleUsageCounts() };
                mOpacityMicromapLink = VkAccelerationStructureTrianglesOpacityMicromapEXT{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_TRIANGLES_OPACITY_MICROMAP_EXT };
                mOpacityMicromapLink.indexType = VK_INDEX_TYPE_UINT32;
                mOpacityMicromapLink.indexBuffer.deviceAddress = micromap->GetIndexAddress();
                mOpacityMicromapLink.indexStride = sizeof( core::i32 );
                mOpacityMicromapLink.usageCountsCount = core::as<core::u32>( usage.size() );
                mOpacityMicromapLink.pUsageCounts = usage.data();
                mOpacityMicromapLink.micromap = micromap->GetHandle();
                triangleGeometry.pNext = &mOpacityMicromapLink;
            }
        }
    }

    auto AccelerationStructure::CreateStorage() -> void {
        auto &device{ *static_cast<Device *>( mDevice ) };

        const bool isTopLevel{ GetType() == renderer::rhi::AccelStructureType::eTopLevel };
        mBuildGeometryInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
        mBuildGeometryInfo.type = isTopLevel ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        mBuildGeometryInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;

        if ( !isTopLevel ) {
            mBuildGeometryInfo.flags |= mCreationDescription.mUpdate == rhi::AccelStructureUpdate::eRefit
                ? VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR : VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;
        }

        mBuildGeometryInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        mBuildGeometryInfo.geometryCount = 1;
        mBuildGeometryInfo.pGeometries = &mGeometryDescription;

        // Query the sizes for this geometry before allocating GPU storage.
        VkAccelerationStructureBuildSizesInfoKHR buildSizes{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };

        if ( mCreationDescription.mCompactedSize != 0 ) {
            buildSizes.accelerationStructureSize = mCreationDescription.mCompactedSize;
        }
        else {
            vkGetAccelerationStructureBuildSizesKHR( device.GetDevice(), VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &mBuildGeometryInfo, &mBuildRangeInfo.primitiveCount, &buildSizes );
        }

        // Scratch addresses must satisfy the device-specific build alignment.
        VkPhysicalDeviceAccelerationStructurePropertiesKHR accelerationStructureProperties{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR };
        VkPhysicalDeviceProperties2 physicalDeviceProperties{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &accelerationStructureProperties };
        vkGetPhysicalDeviceProperties2( device.GetPhysicalDevice()->mPhysicalDevice, &physicalDeviceProperties );

        // Scratch is needed only while building, not when tracing the completed structure.
        mBuildScratchSize = buildSizes.buildScratchSize;
        mRefitScratchSize = buildSizes.updateScratchSize;
        mBuildScratchAlignment = accelerationStructureProperties.minAccelerationStructureScratchOffsetAlignment;

        // Traversal storage remains resident after transient build scratch is released.
        mAccelerationStructureBuffer = mDevice->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( "Acceleration Structure" )
            .SetByteSize( buildSizes.accelerationStructureSize )
            .SetResourceType( rhi::ResourceType::eRawBuffer_SRV )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::AccelStructureStorage ) );

        // Create the KHR object backed by the acceleration-structure buffer.
        VkAccelerationStructureCreateInfoKHR createInfo{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR };
        createInfo.buffer = mAccelerationStructureBuffer->GetNativeHandle( rhi::ObjectType::Vk_Buffer );
        createInfo.size = buildSizes.accelerationStructureSize;
        createInfo.type = mBuildGeometryInfo.type;
        CheckRayTracingResult( vkCreateAccelerationStructureKHR( device.GetDevice(), &createInfo, nullptr, &mAccelerationStructure ) );
        mBuildGeometryInfo.dstAccelerationStructure = mAccelerationStructure;

        // TLAS instances refer to BLAS objects through this device address.
        VkAccelerationStructureDeviceAddressInfoKHR deviceAddressInfo{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR };
        deviceAddressInfo.accelerationStructure = mAccelerationStructure;
        mDeviceAddress = vkGetAccelerationStructureDeviceAddressKHR( device.GetDevice(), &deviceAddressInfo );
    }

    auto AccelerationStructure::CreateClusterStorage() -> void {
        const auto sizes{ QueryClusterSizes() };
        const auto &properties{ static_cast<Device *>( mDevice )->GetClusterProperties() };
        mBuildScratchSize = sizes.buildScratchSize;
        mRefitScratchSize = sizes.buildScratchSize;
        mBuildScratchAlignment = eastl::max<VkDeviceSize>( kPlainStructureAlignment, properties.clusterScratchByteAlignment );

        const auto alignment{ eastl::max<VkDeviceSize>( kPlainStructureAlignment, properties.clusterBottomLevelByteAlignment ) };
        mAccelerationStructureBuffer = mDevice->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( GetType() == rhi::AccelStructureType::eClusters ? "Bottom Level Of Clusters" : "Partitioned Top Level" )
            .SetByteSize( sizes.accelerationStructureSize + alignment )
            .SetResourceType( rhi::ResourceType::eRawBuffer_SRV )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::AccelStructureStorage ) );
        mDeviceAddress = memory::AlignUp( mAccelerationStructureBuffer->GetGpuDeviceAddress(), alignment );
    }

    auto AccelerationStructure::Destroy() -> void {

        if ( mAccelerationStructure ) {
            vkDestroyAccelerationStructureKHR( static_cast<Device *>( mDevice )->GetDevice(), mAccelerationStructure, nullptr );
            mAccelerationStructure = VK_NULL_HANDLE;
        }

        mBottomLevels.clear();
        mInstanceDescriptionBuffer.Reset();
        mAccelerationStructureBuffer.Reset();
        mBuildScratchSize = 0;
        mRefitScratchSize = 0;
        mBuildScratchAlignment = 1;
        mDeviceAddress = 0;
        mIsBuildRecorded = false;
        mIsAllocated = false;
    }
}// namespace mikoto::renderer::vulkan
