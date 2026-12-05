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

        MKT_NODISCARD auto GetAccelerationStructureBuffer() const -> rhi::BufferHandle;
        MKT_NODISCARD auto GetBuildDescription() const -> const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC&;

        MKT_NODISCARD auto IsBuildRecorded() const -> bool;

        ~AccelerationStructure() override;

    private:
        auto Initialize() -> void override;
        auto Destroy() -> void override;

    private:
        rhi::BufferHandle mBuildScratchBuffer{};
        rhi::BufferHandle mInstanceDescriptionBuffer{};
        rhi::BufferHandle mAccelerationStructureBuffer{};

        D3D12_RAYTRACING_GEOMETRY_DESC mGeometryDescription{};
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC mBuildDescription{};

        renderer::rhi::AccelStructureCreateDescription mCreationDescription{};

        bool mIsBuildRecorded{};
    };
}

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_ACCELERATION_STRUCTURE_HH

