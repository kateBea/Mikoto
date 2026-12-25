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

#ifndef MIKOTO_RENDERER_RHI_VULKAN_VULKAN_QUERY_POOL_HH
#define MIKOTO_RENDERER_RHI_VULKAN_VULKAN_QUERY_POOL_HH

#include <volk.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/QueryPool.hh>

namespace mikoto::renderer::vulkan {

    /** Queries of one kind. Reset and read from the CPU. */
    class QueryPool final : public rhi::IQueryPool {
    public:
        explicit QueryPool( const rhi::QueryPoolDescription& description );

        auto SetDebugName( eastl::string_view name ) -> void override;

        auto Reset( core::u32 first, core::u32 count ) -> void override;

        MKT_NODISCARD auto GetPool() const -> VkQueryPool;
        MKT_NODISCARD auto GetDescription() const -> const rhi::QueryPoolDescription& override;
        MKT_NODISCARD auto Read( core::u32 first, eastl::span<core::u64> values ) const -> bool override;

        ~QueryPool() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        VkQueryPool mPool{};
        rhi::QueryPoolDescription mDescription{};
    };
}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_QUERY_POOL_HH
