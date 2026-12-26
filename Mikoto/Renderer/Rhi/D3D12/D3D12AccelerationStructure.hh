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

#ifndef MIKOTO_RENDERER_RHI_D3D12_D3D12_ACCELERATION_STRUCTURE_HH
#define MIKOTO_RENDERER_RHI_D3D12_D3D12_ACCELERATION_STRUCTURE_HH

#include <Core/Platform.hh>

#include <Renderer/Rhi/AccelerationStructure.hh>
#include <Renderer/Rhi/D3D12/D3D12MemoryAllocator.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

namespace mikoto::renderer::d3d12 {

    /**
     * An opacity micromap array ( DXR 1.2 ): an acceleration structure of its own type, built from
     * the uploaded states and descriptions by the command list, before the first bottom level
     * that links it.
     * https://microsoft.github.io/DirectX-Specs/d3d/Raytracing.html#opacity-micromaps
     */
    class OpacityMicromap final : public rhi::IOpacityMicromap {
    public:
        explicit OpacityMicromap( const rhi::OpacityMicromapCreateDescription& description );

        auto SetBuildRecorded( bool isBuildRecorded ) -> void;

        MKT_NODISCARD auto IsBuildRecorded() const -> bool;

        // Zero when every triangle takes a special index: nothing to build.
        MKT_NODISCARD auto GetArrayAddress() const -> D3D12_GPU_VIRTUAL_ADDRESS;
        MKT_NODISCARD auto GetIndexAddress() const -> D3D12_GPU_VIRTUAL_ADDRESS;
        MKT_NODISCARD auto GetStorageBuffer() const -> rhi::BufferHandle;
        MKT_NODISCARD auto GetBuildDescription() const -> const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC&;

        ~OpacityMicromap() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto Upload( eastl::string_view name, const void* data, core::usize size, rhi::BufferUsageFlags usage ) -> rhi::BufferHandle;

    private:
        rhi::OpacityMicromapCreateDescription mCreationDescription{};

        rhi::BufferHandle mStateBuffer{};
        rhi::BufferHandle mDescriptionBuffer{};
        rhi::BufferHandle mIndexBuffer{};
        rhi::BufferHandle mStorageBuffer{};
        rhi::BufferHandle mBuildScratchBuffer{};

        eastl::vector<D3D12_RAYTRACING_OPACITY_MICROMAP_HISTOGRAM_ENTRY> mHistogram{};
        D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_DESC mArrayDescription{};
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC mBuildDescription{};
        D3D12_GPU_VIRTUAL_ADDRESS mArrayAddress{};
        D3D12_GPU_VIRTUAL_ADDRESS mIndexAddress{};
        bool mIsBuildRecorded{};
    };

    class AccelerationStructure final : public rhi::IAccelerationStructure {
    public:
        explicit AccelerationStructure( const rhi::AccelStructureCreateDescription& description );

        // Tracks build-command recording for dependency builds, not GPU completion.
        auto SetBuildRecorded( bool isBuildRecorded ) -> void;

        MKT_NODISCARD auto GetAddress() const -> rhi::DeviceAddress override;
        MKT_NODISCARD auto GetType() const -> rhi::AccelStructureType override;

        MKT_NODISCARD auto GetInstanceDescriptions() const -> const eastl::vector<rhi::RayTracingInstance>&;
        MKT_NODISCARD auto GetVertexBuffer() const -> rhi::BufferHandle;
        MKT_NODISCARD auto GetIndexBuffer() const -> rhi::BufferHandle;
        // The bottom level's micromap, built before it; null when it has none.
        MKT_NODISCARD auto GetOpacityMicromap() -> OpacityMicromap*;

        MKT_NODISCARD auto GetAccelerationStructureBuffer() const -> rhi::BufferHandle;
        MKT_NODISCARD auto GetBuildDescription() const -> const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC&;

        MKT_NODISCARD auto GetUpdate() const -> rhi::AccelStructureUpdate;
        MKT_NODISCARD auto GetScratchSize( bool isRefit ) const -> core::u64;

        MKT_NODISCARD auto IsBuildRecorded() const -> bool;

        ~AccelerationStructure() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        core::u64 mBuildScratchSize{};
        core::u64 mRefitScratchSize{};
        rhi::BufferHandle mInstanceDescriptionBuffer{};
        rhi::BufferHandle mAccelerationStructureBuffer{};

        D3D12_RAYTRACING_GEOMETRY_DESC mGeometryDescription{};
        // With a micromap the triangles and the micromap link live apart, pointed to by the geometry.
        D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC mMicromapTriangles{};
        D3D12_RAYTRACING_GEOMETRY_OMM_LINKAGE_DESC mMicromapLink{};
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC mBuildDescription{};

        renderer::rhi::AccelStructureCreateDescription mCreationDescription{};

        bool mIsBuildRecorded{};
    };
}

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_ACCELERATION_STRUCTURE_HH

