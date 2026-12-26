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


#ifndef MIKOTO_RENDERER_RAY_TRACING_RAY_SCENE_PARTITIONS_HH
#define MIKOTO_RENDERER_RAY_TRACING_RAY_SCENE_PARTITIONS_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/AccelerationStructure.hh>
#include <Renderer/Rhi/CommandList.hh>

namespace mikoto::renderer {

    /** What the last build of a partitioned scene did. */
    struct RayScenePartitionStatistics {
        core::u32 mInstances{};
        core::u32 mPartitions{};
        core::u32 mLooseInstances{};
        core::u32 mWrittenInstances{};
    };

    /**
     * A scene for rays whose instances lie in partitions of neighbors, so that a change builds only what is around it
     * ( GpuFeatureSupportFlagsBits::PartitionedTopLevels ). What moves is kept apart from them, one by one, and settles
     * into partitions again once too much of it stands still.
     * https://github.com/nvpro-samples/vk_partitioned_tlas
     */
    class RayScenePartitions final {
    public:
        MKT_NODISCARD static auto IsSupported( const rhi::IGpuDevice &device ) -> bool;

        /**
         * Brings the scene up to date and records its build.
         * @param instances All of them; shaders know each by its place in here.
         * @param rebuilt The bottom levels that hold other vertices than last time, under the same address.
         * @return The scene, another one when there wasn't room; empty when the device can't hold as many instances.
         */
        MKT_NODISCARD auto Build( rhi::ICommandList &commands, eastl::span<const rhi::RayTracingInstance> instances,
            eastl::span<const rhi::IAccelerationStructure *const> rebuilt ) -> rhi::AccelStructureHandle;

        auto Clear() -> void;

        MKT_NODISCARD auto GetStatistics() const -> const RayScenePartitionStatistics & { return mStatistics; }

    private:
        // [Internal types]
        struct Place {
            rhi::RayTracingInstance mInstance{};
            core::u32 mPartition{ rhi::kNoPartition };
            bool mIsMoving{}; /**< changed in the build at hand */
            bool mIsDirty{};
        };

    private:
        // [Internal usage]
        /** Another scene with room for @p count instances. */
        MKT_NODISCARD auto Resize( rhi::IGpuDevice &device, core::usize count ) -> bool;
        auto Settle( core::usize count ) -> void;

    private:
        rhi::AccelStructureHandle mScene{};
        rhi::PartitionCapacity mCapacity{};
        eastl::vector<Place> mPlaces{}; /**< as many as mCapacity has instances */
        core::u32 mUsedPartitions{};
        RayScenePartitionStatistics mStatistics{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_RAY_TRACING_RAY_SCENE_PARTITIONS_HH
