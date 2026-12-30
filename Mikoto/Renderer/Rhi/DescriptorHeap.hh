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

#ifndef MIKOTO_RENDERER_RHI_DESCRIPTOR_HEAP_HH
#define MIKOTO_RENDERER_RHI_DESCRIPTOR_HEAP_HH

#include <mutex>

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/AccelerationStructure.hh>
#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/Descriptor.hh>
#include <Renderer/Rhi/Pipeline.hh>
#include <Renderer/Rhi/ShaderResource.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::renderer::rhi {

    class IGpuDevice;

    /** How full the heap is, by kind. */
    struct DescriptorHeapStatistics {
        eastl::array<core::u32, static_cast<core::usize>( DescriptorKind::eCount )> mUsed{};
        eastl::array<core::u32, static_cast<core::usize>( DescriptorKind::eCount )> mCapacity{};
    };

    /**
     * Everything shaders can index, in one table per device that is bound once per command list.
     *
     * A resource has the same number in every view and frame graph, from the first question until it goes.
     * It goes after the last recording that could use it ( ResourceLifetimes ), so its number is free by
     * then. A free place shows an empty resource, never the old one: a number that was kept too long
     * gives a visible wrong color instead of a lost device.
     */
    class DescriptorHeap final {
    public:
        explicit DescriptorHeap( IGpuDevice &device );

        /** Once the device can create resources. */
        auto Initialize() -> void;
        auto Shutdown() -> void;

        /** Gives a place back, when its resource goes. */
        auto Release( DescriptorKind kind, core::u32 index ) -> void;

        MKT_NODISCARD auto GetIndex( ISampler &sampler ) -> core::u32;
        MKT_NODISCARD auto GetIndex( IAccelerationStructure &structure ) -> core::u32;

        /** For reading all of it. */
        MKT_NODISCARD auto GetIndex( ITexture &texture ) -> core::u32;
        MKT_NODISCARD auto GetIndex( IBuffer &buffer ) -> core::u32;

        /** For writing. A shader writes one mip through one number. */
        MKT_NODISCARD auto GetStorageIndex( ITexture &texture, core::u32 mip = 0 ) -> core::u32;
        MKT_NODISCARD auto GetStorageIndex( IBuffer &buffer ) -> core::u32;

        /** What a command list binds, and the layout every pipeline that indexes it is made with. */
        MKT_NODISCARD auto GetTable() const -> const DescriptorTableHandle &;
        MKT_NODISCARD auto GetPipelineLayout() const -> const PipelineLayoutHandle &;

        MKT_NODISCARD auto GetStatistics() const -> DescriptorHeapStatistics;

    private:
        // [Internal usage]
        auto CreateEmptyResources() -> void;
        auto FillEmptyTexture() -> void;

        MKT_NODISCARD auto Find( ShaderResource &resource, DescriptorKind kind, core::u32 mip, const BindingTableItem &item ) -> core::u32;

    private:
        IGpuDevice *mDevice{};

        DescriptorTableHandle mTable{};
        PipelineLayoutHandle mPipelineLayout{};

        // What free places show.
        BufferHandle mEmptyBuffer{};
        TextureHandle mEmptyTexture{};
        SamplerHandle mEmptySampler{};

        mutable std::mutex mStatisticsMutex{};
        DescriptorHeapStatistics mStatistics{};
    };
}

#endif// MIKOTO_RENDERER_RHI_DESCRIPTOR_HEAP_HH
