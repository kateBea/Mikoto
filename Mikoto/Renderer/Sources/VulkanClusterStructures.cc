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


#include <EASTL/algorithm.h>
#include <EASTL/vector.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Memory/Allocator.hh>

#include <Renderer/Rhi/Vulkan/VulkanAccelerationStructure.hh>
#include <Renderer/Rhi/Vulkan/VulkanDevice.hh>
#include <Renderer/Rhi/Vulkan/VulkanHelpers.hh>

// Bottom levels made of clusters ( VK_NV_cluster_acceleration_structure ) and scenes built in partitions
// ( VK_NV_partitioned_acceleration_structure ).
// https://docs.vulkan.org/features/latest/features/proposals/VK_NV_cluster_acceleration_structure.html
// https://docs.vulkan.org/features/latest/features/proposals/VK_NV_partitioned_acceleration_structure.html
// https://github.com/nvpro-samples/vk_lod_clusters

namespace mikoto::renderer::vulkan {

    using namespace mikoto::core;

    // Clusters are asked about and built with the same limits, whatever else a call holds. Few have more.
    static constexpr u32 kOrdinaryClusterTriangles{ 128 };
    static constexpr u32 kOrdinaryClusterVertices{ 128 };

    // The most general building order that traces fast; asking and building have to agree on it.
    static constexpr VkBuildAccelerationStructureFlagsKHR kClusterFlags{ VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR };

    static auto GetPartitionInput( const rhi::PartitionCapacity &capacity ) -> VkPartitionedAccelerationStructureInstancesInputNV {
        return {
            .sType = VK_STRUCTURE_TYPE_PARTITIONED_ACCELERATION_STRUCTURE_INSTANCES_INPUT_NV,
            .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
            .instanceCount = capacity.mInstances,
            .maxInstancePerPartitionCount = capacity.mInstancesPerPartition,
            .partitionCount = capacity.mPartitions,
            .maxInstanceInGlobalPartitionCount = capacity.mLooseInstances,
        };
    }

    template<typename T>
    static auto GetBytes( const eastl::vector<T> &values ) -> eastl::span<const ubyte> {
        return { reinterpret_cast<const ubyte *>( values.data() ), values.size() * sizeof( T ) };
    }

    // ------------------------------------------------------------------------------------
    // Device
    // ------------------------------------------------------------------------------------

    auto Device::QueryRayTracingLimits() -> void {
        const bool hasPartitions{ IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::PartitionedTopLevels ) && IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::PartitionedTopLevels ) };
        VkPhysicalDevicePartitionedAccelerationStructurePropertiesNV partitions{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PARTITIONED_ACCELERATION_STRUCTURE_PROPERTIES_NV };
        VkPhysicalDeviceProperties2 properties{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };

        if ( hasPartitions ) {
            partitions.pNext = properties.pNext;
            properties.pNext = &partitions;
        }

        if ( AreClusterStructuresEnabled() ) {
            mClusterProperties.pNext = properties.pNext;
            properties.pNext = &mClusterProperties;
        }

        vkGetPhysicalDeviceProperties2( mPhysicalDevice->mPhysicalDevice, &properties );
        mClusterProperties.pNext = nullptr;
        mMaximumPartitions = partitions.maxPartitionCount;
    }

    auto Device::GetRayTracingLimits() const -> rhi::RayTracingLimits {
        return {
            .mClusterVertices = mClusterProperties.maxVerticesPerCluster,
            .mClusterTriangles = mClusterProperties.maxTrianglesPerCluster,
            .mClusterAlignment = mClusterProperties.clusterByteAlignment,
            .mPartitions = mMaximumPartitions,
        };
    }

    // What rays meet has to be asked for, be there, and have rays to meet it.
    static auto IsUsedByRays( const Device &device, const rhi::GpuFeatureSupportFlags feature ) -> bool {
        const auto isUsed{ [&device]( const rhi::GpuFeatureSupportFlags asked ) {
            return device.IsFeatureRequested( asked ) && device.IsFeatureSupported( asked );
        } };

        return isUsed( feature ) && ( isUsed( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) || isUsed( rhi::GpuFeatureSupportFlagsBits::RayQueries ) );
    }

    auto Device::AreClusterStructuresEnabled() const -> bool {
        return IsUsedByRays( *this, rhi::GpuFeatureSupportFlagsBits::ClusterStructures );
    }

    auto Device::AreRayTracingTubesEnabled() const -> bool {
        return IsUsedByRays( *this, rhi::GpuFeatureSupportFlagsBits::RayTracingTubes );
    }

    auto Device::GetClusterProperties() const -> const VkPhysicalDeviceClusterAccelerationStructurePropertiesNV & {
        return mClusterProperties;
    }

    // ------------------------------------------------------------------------------------
    // Structures
    // ------------------------------------------------------------------------------------

    auto AccelerationStructure::QueryClusterSizes() -> VkAccelerationStructureBuildSizesInfoKHR {
        auto &device{ *static_cast<Device *>( mDevice ) };

        if ( mCreationDescription.mType == rhi::AccelStructureType::ePartitions ) {
            const auto input{ GetPartitionInput( mCreationDescription.mPartitions ) };
            VkAccelerationStructureBuildSizesInfoKHR sizes{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
            vkGetPartitionedAccelerationStructuresBuildSizesNV( device.GetDevice(), &input, &sizes );
            // The same memory serves the first build and every one that follows.
            sizes.buildScratchSize = eastl::max( sizes.buildScratchSize, sizes.updateScratchSize );
            return sizes;
        }

        const auto count{ static_cast<u32>( mCreationDescription.mClusters.size() ) };
        VkClusterAccelerationStructureClustersBottomLevelInputNV input{
            .sType = VK_STRUCTURE_TYPE_CLUSTER_ACCELERATION_STRUCTURE_CLUSTERS_BOTTOM_LEVEL_INPUT_NV,
            .maxTotalClusterCount = count,
            .maxClusterCountPerAccelerationStructure = count,
        };
        VkClusterAccelerationStructureInputInfoNV info{
            .sType = VK_STRUCTURE_TYPE_CLUSTER_ACCELERATION_STRUCTURE_INPUT_INFO_NV,
            .maxAccelerationStructureCount = 1,
            .flags = kClusterFlags,
            .opType = VK_CLUSTER_ACCELERATION_STRUCTURE_OP_TYPE_BUILD_CLUSTERS_BOTTOM_LEVEL_NV,
            .opMode = VK_CLUSTER_ACCELERATION_STRUCTURE_OP_MODE_EXPLICIT_DESTINATIONS_NV,
        };
        info.opInput.pClustersBottomLevel = &input;
        VkAccelerationStructureBuildSizesInfoKHR sizes{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
        vkGetClusterAccelerationStructureBuildSizesNV( device.GetDevice(), &info, &sizes );
        return sizes;
    }

    // ------------------------------------------------------------------------------------
    // Commands
    // ------------------------------------------------------------------------------------

    auto CommandList::StageBuildInput( const eastl::string_view name, const eastl::span<const ubyte> bytes ) -> rhi::DeviceAddress {
        // The last handle goes here; the memory stays until the recording is done with it. Lists of targets have to be
        // storage buffers as well.
        auto buffer{ mDevice->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( bytes.size() )
            .SetHeapType( rhi::HeapType::eUpload )
            .SetResourceType( rhi::ResourceType::eRawBuffer_SRV )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::AccelStructureBuildInput | rhi::BufferUsageFlagsBits::Structured ) ) };
        CheckUse( buffer.GetPtr() );
        Write( buffer.GetPtr(), 0, bytes.data(), bytes.size() );
        return buffer->GetGpuDeviceAddress();
    }

    auto CommandList::GetBuildScratch( const VkDeviceSize bytes, const VkDeviceSize alignment ) -> rhi::DeviceAddress {
        auto scratch{ mDevice->CreateBuffer( rhi::BufferCreateDescription{}
            .SetName( "Acceleration Structure Scratch" )
            .SetByteSize( bytes + alignment )
            .SetResourceType( rhi::ResourceType::eRawBuffer_UAV )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::AccelStructureScratch ) ) };
        CheckUse( scratch.GetPtr() );
        return memory::AlignUp( scratch->GetGpuDeviceAddress(), alignment );
    }

    auto CommandList::RecordClusters( const eastl::span<const rhi::ClusterGeometry> clusters, rhi::IBuffer *sizes ) -> void {
        auto &device{ *core::checked_cast<Device *>( mDevice ) };
        const auto &properties{ device.GetClusterProperties() };

        if ( !device.AreClusterStructuresEnabled() ) {
            MKT_THROW_RUNTIME_ERROR( "This device has no ray-tracing clusters." );
        }

        eastl::vector<VkClusterAccelerationStructureBuildTriangleClusterInfoNV> infos{};
        eastl::vector<VkDeviceAddress> targets{};
        infos.reserve( clusters.size() );
        targets.reserve( clusters.size() );
        VkClusterAccelerationStructureTriangleClusterInputNV input{
            .sType = VK_STRUCTURE_TYPE_CLUSTER_ACCELERATION_STRUCTURE_TRIANGLE_CLUSTER_INPUT_NV,
            .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
            .maxClusterUniqueGeometryCount = 1,
            .maxClusterTriangleCount = eastl::min( kOrdinaryClusterTriangles, properties.maxTrianglesPerCluster ),
            .maxClusterVertexCount = eastl::min( kOrdinaryClusterVertices, properties.maxVerticesPerCluster ),
        };

        for ( const auto &cluster: clusters ) {
            if ( cluster.mTriangleCount > properties.maxTrianglesPerCluster || cluster.mVertexCount > properties.maxVerticesPerCluster ) {
                MKT_THROW_RUNTIME_ERROR( "A ray-tracing cluster has more triangles or vertices than the device takes." );
            }

            input.maxClusterTriangleCount = eastl::max( input.maxClusterTriangleCount, cluster.mTriangleCount );
            input.maxClusterVertexCount = eastl::max( input.maxClusterVertexCount, cluster.mVertexCount );
            input.maxTotalTriangleCount += cluster.mTriangleCount;
            input.maxTotalVertexCount += cluster.mVertexCount;

            auto &info{ infos.emplace_back() };
            info.clusterID = cluster.mID;
            info.triangleCount = cluster.mTriangleCount;
            info.vertexCount = cluster.mVertexCount;
            info.indexType = VK_CLUSTER_ACCELERATION_STRUCTURE_INDEX_FORMAT_8BIT_NV;
            info.baseGeometryIndexAndGeometryFlags.geometryFlags = VK_CLUSTER_ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE_BIT_NV;
            info.indexBufferStride = sizeof( u8 );
            info.vertexBufferStride = sizeof( float3 );
            info.indexBuffer = cluster.mIndices;
            info.vertexBuffer = cluster.mVertices;
            targets.push_back( cluster.mTarget );
        }

        VkClusterAccelerationStructureCommandsInfoNV command{ .sType = VK_STRUCTURE_TYPE_CLUSTER_ACCELERATION_STRUCTURE_COMMANDS_INFO_NV };
        command.input = {
            .sType = VK_STRUCTURE_TYPE_CLUSTER_ACCELERATION_STRUCTURE_INPUT_INFO_NV,
            .maxAccelerationStructureCount = static_cast<u32>( infos.size() ),
            .flags = kClusterFlags,
            .opType = VK_CLUSTER_ACCELERATION_STRUCTURE_OP_TYPE_BUILD_TRIANGLE_CLUSTER_NV,
            .opMode = sizes ? VK_CLUSTER_ACCELERATION_STRUCTURE_OP_MODE_COMPUTE_SIZES_NV : VK_CLUSTER_ACCELERATION_STRUCTURE_OP_MODE_EXPLICIT_DESTINATIONS_NV,
        };
        command.input.opInput.pTriangleClusters = &input;

        VkAccelerationStructureBuildSizesInfoKHR needs{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
        vkGetClusterAccelerationStructureBuildSizesNV( device.GetDevice(), &command.input, &needs );

        command.scratchData = GetBuildScratch( needs.buildScratchSize, properties.clusterScratchByteAlignment );
        command.srcInfosArray = {
            .deviceAddress = StageBuildInput( "Ray-Tracing Clusters", GetBytes( infos ) ),
            .stride = sizeof( infos[0] ),
            .size = infos.size() * sizeof( infos[0] ),
        };

        if ( sizes ) {
            CheckUse( sizes );
            MKT_ASSERT( sizes->GetSizeBytes() >= infos.size() * sizeof( u32 ), "Too little room for the clusters' sizes" );
            command.dstSizesArray = {
                .deviceAddress = sizes->GetGpuDeviceAddress(),
                .stride = sizeof( u32 ),
                .size = infos.size() * sizeof( u32 ),
            };
        }
        else {
            command.dstAddressesArray = {
                .deviceAddress = StageBuildInput( "Ray-Tracing Cluster Targets", GetBytes( targets ) ),
                .stride = sizeof( targets[0] ),
                .size = targets.size() * sizeof( targets[0] ),
            };
        }

        SetAccelStructureBarrier();
        vkCmdBuildClusterAccelerationStructureIndirectNV( mCurrentCommandBuffer, &command );
        SetAccelStructureBarrier();
    }

    auto CommandList::MeasureClusters( const eastl::span<const rhi::ClusterGeometry> clusters, rhi::IBuffer *sizes ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !clusters.empty() ) {
            RecordClusters( clusters, sizes );
        }
    }

    auto CommandList::BuildClusters( const eastl::span<const rhi::ClusterGeometry> clusters ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !clusters.empty() ) {
            RecordClusters( clusters, nullptr );
        }
    }

    auto CommandList::BuildFromClusters( const eastl::span<AccelerationStructure *const> structures ) -> void {
        auto &device{ *core::checked_cast<Device *>( mDevice ) };

        // One buffer: every structure's description, where each goes, then the clusters of all of them.
        using Info = VkClusterAccelerationStructureBuildClustersBottomLevelInfoNV;
        eastl::vector<Info> infos{};
        eastl::vector<VkDeviceAddress> targets{};
        eastl::vector<VkDeviceAddress> clusters{};
        VkClusterAccelerationStructureClustersBottomLevelInputNV input{ .sType = VK_STRUCTURE_TYPE_CLUSTER_ACCELERATION_STRUCTURE_CLUSTERS_BOTTOM_LEVEL_INPUT_NV };

        for ( const auto *structure: structures ) {
            const auto &own{ structure->GetClusters() };
            const auto count{ static_cast<u32>( own.size() ) };
            infos.push_back( Info{
                .clusterReferencesCount = count,
                .clusterReferencesStride = sizeof( VkDeviceAddress ),
                .clusterReferences = clusters.size() * sizeof( VkDeviceAddress ),
            } );
            targets.push_back( structure->GetAddress() );
            clusters.insert( clusters.end(), own.begin(), own.end() );
            input.maxClusterCountPerAccelerationStructure = eastl::max( input.maxClusterCountPerAccelerationStructure, count );
        }

        input.maxTotalClusterCount = static_cast<u32>( clusters.size() );
        const auto references{ StageBuildInput( "Clusters Of Bottom Levels", GetBytes( clusters ) ) };

        for ( auto &info: infos ) {
            info.clusterReferences += references;
        }

        VkClusterAccelerationStructureCommandsInfoNV command{ .sType = VK_STRUCTURE_TYPE_CLUSTER_ACCELERATION_STRUCTURE_COMMANDS_INFO_NV };
        command.input = {
            .sType = VK_STRUCTURE_TYPE_CLUSTER_ACCELERATION_STRUCTURE_INPUT_INFO_NV,
            .maxAccelerationStructureCount = static_cast<u32>( infos.size() ),
            .flags = kClusterFlags,
            .opType = VK_CLUSTER_ACCELERATION_STRUCTURE_OP_TYPE_BUILD_CLUSTERS_BOTTOM_LEVEL_NV,
            .opMode = VK_CLUSTER_ACCELERATION_STRUCTURE_OP_MODE_EXPLICIT_DESTINATIONS_NV,
        };
        command.input.opInput.pClustersBottomLevel = &input;

        VkAccelerationStructureBuildSizesInfoKHR needs{ VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
        vkGetClusterAccelerationStructureBuildSizesNV( device.GetDevice(), &command.input, &needs );

        command.scratchData = GetBuildScratch( needs.buildScratchSize, device.GetClusterProperties().clusterScratchByteAlignment );
        command.srcInfosArray = {
            .deviceAddress = StageBuildInput( "Bottom Levels Of Clusters", GetBytes( infos ) ),
            .stride = sizeof( Info ),
            .size = infos.size() * sizeof( Info ),
        };
        command.dstAddressesArray = {
            .deviceAddress = StageBuildInput( "Bottom Level Targets", GetBytes( targets ) ),
            .stride = sizeof( VkDeviceAddress ),
            .size = targets.size() * sizeof( VkDeviceAddress ),
        };

        SetAccelStructureBarrier();
        vkCmdBuildClusterAccelerationStructureIndirectNV( mCurrentCommandBuffer, &command );

        for ( auto *structure: structures ) {
            structure->SetBuildRecorded( true );
        }
    }

    auto CommandList::WriteInstances( rhi::IAccelerationStructure *scene, const eastl::span<const rhi::PartitionedInstance> instances ) -> void {
        MKT_BEGIN_PROFILER();

        auto *structure{ core::checked_cast<AccelerationStructure *>( scene ) };

        if ( !structure || structure->GetType() != rhi::AccelStructureType::ePartitions ) {
            MKT_THROW_RUNTIME_ERROR( "Instances are written into partitioned scenes only." );
        }

        if ( instances.empty() ) {
            return;
        }

        CheckUse( structure );
        eastl::vector<VkPartitionedAccelerationStructureWriteInstanceDataNV> writes{};
        writes.reserve( instances.size() );

        for ( const auto &place: instances ) {
            const auto &instance{ place.mInstance };
            auto &write{ writes.emplace_back() };
            std::memcpy( &write.transform, instance.mTransform.data(), sizeof( write.transform ) );
            write.instanceID = instance.mInstanceID;
            write.instanceMask = instance.mMask;
            write.instanceFlags = ( instance.mIsDoubleSided ? VK_PARTITIONED_ACCELERATION_STRUCTURE_INSTANCE_FLAG_TRIANGLE_FACING_CULL_DISABLE_BIT_NV : 0 ) |
                                  ( instance.mIsOpaque ? 0 : VK_PARTITIONED_ACCELERATION_STRUCTURE_INSTANCE_FLAG_FORCE_NO_OPAQUE_BIT_NV );
            write.instanceIndex = place.mIndex;
            write.partitionIndex = place.mPartition == rhi::kNoPartition ? VK_PARTITIONED_ACCELERATION_STRUCTURE_PARTITION_INDEX_GLOBAL_NV : place.mPartition;
            write.accelerationStructure = instance.mBottomLevel ? instance.mBottomLevel->GetAddress() : 0;

            MKT_ASSERT( !instance.mBottomLevel || core::checked_cast<const AccelerationStructure *>( instance.mBottomLevel.GetPtr() )->IsBuildRecorded(),
                "A scene needs its bottom levels built in a call before" );
        }

        structure->HoldBottomLevels( instances );

        const eastl::vector<VkBuildPartitionedAccelerationStructureIndirectCommandNV> commands{ {
            .opType = VK_PARTITIONED_ACCELERATION_STRUCTURE_OP_TYPE_WRITE_INSTANCE_NV,
            .argCount = static_cast<u32>( writes.size() ),
            .argData = {
                .startAddress = StageBuildInput( "Partitioned Instances", GetBytes( writes ) ),
                .strideInBytes = sizeof( writes[0] ),
            },
        } };
        const eastl::vector<u32> count{ 1u };

        // In place: what isn't written stays as it is.
        const VkBuildPartitionedAccelerationStructureInfoNV build{
            .sType = VK_STRUCTURE_TYPE_BUILD_PARTITIONED_ACCELERATION_STRUCTURE_INFO_NV,
            .input = GetPartitionInput( structure->GetPartitions() ),
            .srcAccelerationStructureData = structure->IsBuildRecorded() ? structure->GetAddress() : 0,
            .dstAccelerationStructureData = structure->GetAddress(),
            .scratchData = GetBuildScratch( structure->GetScratchSize( false ), structure->GetBuildScratchAlignment() ),
            .srcInfos = StageBuildInput( "Partition Commands", GetBytes( commands ) ),
            .srcInfosCount = StageBuildInput( "Partition Command Count", GetBytes( count ) ),
        };

        SetAccelStructureBarrier();
        vkCmdBuildPartitionedAccelerationStructuresNV( mCurrentCommandBuffer, &build );
        structure->SetBuildRecorded( true );
        SetAccelStructureBarrier();
    }
}// namespace mikoto::renderer::vulkan
