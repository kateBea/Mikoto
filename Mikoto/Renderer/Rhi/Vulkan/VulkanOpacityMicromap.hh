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

#ifndef MIKOTO_RENDERER_RHI_VULKAN_VULKAN_OPACITY_MICROMAP_HH
#define MIKOTO_RENDERER_RHI_VULKAN_VULKAN_OPACITY_MICROMAP_HH

#include <EASTL/vector.h>

#include <volk.h>

#include <Core/Platform.hh>

#include <Renderer/Rhi/AccelerationStructure.hh>

// https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_opacity_micromap.html

namespace mikoto::renderer::vulkan {

    /**
     * An opacity micromap array ( VK_EXT_opacity_micromap ). Its inputs are uploaded when it is
     * created; the command list builds it with the first bottom-level structure that uses it.
     */
    class OpacityMicromap final : public rhi::IOpacityMicromap {
    public:
        explicit OpacityMicromap( const rhi::OpacityMicromapCreateDescription &description );

        DISABLE_COPY_AND_MOVE_FOR( OpacityMicromap );

        // Tracks build-command recording, as AccelerationStructure does, not GPU completion.
        auto SetBuildRecorded( bool isBuildRecorded ) -> void;

        MKT_NODISCARD auto IsBuildRecorded() const -> bool;

        // Null when every triangle takes a special index: nothing to build.
        MKT_NODISCARD auto GetHandle() const -> VkMicromapEXT;
        MKT_NODISCARD auto GetBuildInfo() const -> const VkMicromapBuildInfoEXT &;
        MKT_NODISCARD auto GetBuildScratchSize() const -> VkDeviceSize;
        MKT_NODISCARD auto GetIndexAddress() const -> VkDeviceAddress;
        // How many geometry triangles use each ( level, format ): the BLAS's size query needs it.
        MKT_NODISCARD auto GetTriangleUsageCounts() const -> const eastl::vector<VkMicromapUsageEXT> &;

        ~OpacityMicromap() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto Upload( eastl::string_view name, const void *data, core::usize size, rhi::BufferUsageFlags usage ) -> rhi::BufferHandle;

    private:
        rhi::OpacityMicromapCreateDescription mCreationDescription{};

        // Build inputs, kept until the structure goes: a recorded build reads them later.
        rhi::BufferHandle mStateBuffer{};
        rhi::BufferHandle mTriangleBuffer{};
        rhi::BufferHandle mIndexBuffer{};
        rhi::BufferHandle mStorageBuffer{};

        // How many micromaps share each ( subdivision level, format ); the build info points here.
        eastl::vector<VkMicromapUsageEXT> mUsageCounts{};
        eastl::vector<VkMicromapUsageEXT> mTriangleUsageCounts{};

        VkMicromapEXT mMicromap{};
        VkMicromapBuildInfoEXT mBuildInfo{};
        VkDeviceSize mBuildScratchSize{};
        VkDeviceAddress mIndexAddress{};
        bool mIsBuildRecorded{};
    };
}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_OPACITY_MICROMAP_HH
