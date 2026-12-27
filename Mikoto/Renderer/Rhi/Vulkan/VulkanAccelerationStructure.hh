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

#ifndef MIKOTO_RENDERER_RHI_VULKAN_VULKAN_ACCELERATION_STRUCTURE_HH
#define MIKOTO_RENDERER_RHI_VULKAN_VULKAN_ACCELERATION_STRUCTURE_HH

#include <Core/Platform.hh>

#include <Renderer/Rhi/AccelerationStructure.hh>
#include <Renderer/Rhi/Vulkan/VulkanMemoryAllocator.hh>
#include <Renderer/Rhi/Vulkan/VulkanOpacityMicromap.hh>

// https://docs.vulkan.org/tutorial/latest/courses/18_Ray_tracing/02_Acceleration_structures.html

namespace mikoto::renderer::vulkan {


    class AccelerationStructure final : public rhi::IAccelerationStructure {
    public:
        explicit AccelerationStructure( const rhi::AccelStructureCreateDescription &description );

        DISABLE_COPY_AND_MOVE_FOR( AccelerationStructure );

        // Tracks build-command recording for dependency builds, not GPU completion.
        auto SetBuildRecorded( bool isBuildRecorded ) -> void;

        MKT_NODISCARD auto GetHandle() const -> VkAccelerationStructureKHR;
        MKT_NODISCARD auto GetAddress() const -> rhi::DeviceAddress override;
        MKT_NODISCARD auto GetType() const -> rhi::AccelStructureType override;

        MKT_NODISCARD auto GetInstanceDescriptions() const -> const eastl::vector<rhi::RayTracingInstance>&;
        MKT_NODISCARD auto GetVertexBuffer() const -> rhi::BufferHandle;
        MKT_NODISCARD auto GetIndexBuffer() const -> rhi::BufferHandle;
        // The bottom level's micromap, built before it; null when it has none.
        MKT_NODISCARD auto GetOpacityMicromap() -> OpacityMicromap *;

        /** Keeps the bottom levels of a partitioned scene's places alive, and lets go of those before. */
        auto HoldBottomLevels( eastl::span<const rhi::PartitionedInstance> instances ) -> void;
        MKT_NODISCARD auto GetPartitions() const -> const rhi::PartitionCapacity&;
        MKT_NODISCARD auto GetClusters() const -> const eastl::vector<rhi::DeviceAddress>&;

        MKT_NODISCARD auto GetUpdate() const -> rhi::AccelStructureUpdate;
        MKT_NODISCARD auto GetScratchSize( bool isRefit ) const -> VkDeviceSize;
        MKT_NODISCARD auto GetBuildScratchAlignment() const -> VkDeviceSize;
        MKT_NODISCARD auto GetBuildRangeInfo() const -> const VkAccelerationStructureBuildRangeInfoKHR&;
        MKT_NODISCARD auto GetBuildGeometryInfo() const -> const VkAccelerationStructureBuildGeometryInfoKHR&;

        MKT_NODISCARD auto IsBuildRecorded() const -> bool;

        ~AccelerationStructure() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        // Describe BLAS triangles or TLAS instances before querying build sizes.
        auto PrepareGeometry() -> void;

        // Query build storage requirements, allocate AS storage and create the KHR object.
        auto CreateStorage() -> void;

        // The same for structures of clusters and partitions, which are plain memory without an object.
        auto CreateClusterStorage() -> void;
        MKT_NODISCARD auto QueryClusterSizes() -> VkAccelerationStructureBuildSizesInfoKHR;

    private:
        renderer::rhi::AccelStructureCreateDescription mCreationDescription{};

        // Acceleration-structure and instance storage belong to the structure; build scratch belongs to the recording.
        rhi::BufferHandle mAccelerationStructureBuffer{};
        rhi::BufferHandle mInstanceDescriptionBuffer{};
        VkDeviceSize mBuildScratchSize{};
        VkDeviceSize mRefitScratchSize{};
        VkDeviceSize mBuildScratchAlignment{ 1 };

        // Native object and address used by TLAS instances.
        VkAccelerationStructureKHR mAccelerationStructure{};
        VkDeviceAddress mDeviceAddress{};

        // Build description consumed when the command list records Build().
        VkAccelerationStructureGeometryKHR mGeometryDescription{};
        VkAccelerationStructureTrianglesOpacityMicromapEXT mOpacityMicromapLink{};
        VkAccelerationStructureGeometryLinearSweptSpheresDataNV mTubes{};
        VkAccelerationStructureBuildGeometryInfoKHR mBuildGeometryInfo{};
        VkAccelerationStructureBuildRangeInfoKHR mBuildRangeInfo{};

        eastl::vector<rhi::AccelStructureHandle> mBottomLevels{};// by a partitioned scene's places

        bool mIsBuildRecorded{};
    };
}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_ACCELERATION_STRUCTURE_HH
