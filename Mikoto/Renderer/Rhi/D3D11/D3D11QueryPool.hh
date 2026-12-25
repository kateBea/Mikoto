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

#ifndef MIKOTO_RENDERER_RHI_D3D11_D3D11_QUERY_POOL_HH
#define MIKOTO_RENDERER_RHI_D3D11_D3D11_QUERY_POOL_HH

#include <Core/Platform.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <Platform/Windows/Windows.hh>

#include <EASTL/vector.h>

#include <d3d11.h>
#include <wrl.h>

#include <Renderer/Rhi/QueryPool.hh>

namespace mikoto::renderer::d3d11 {

    /** Timestamps, the only kind this backend has. */
    class QueryPool final : public rhi::IQueryPool {
    public:
        explicit QueryPool( const rhi::QueryPoolDescription &description );

        auto Reset( core::u32 first, core::u32 count ) -> void override;

        MKT_NODISCARD auto GetQuery( core::u32 index ) const -> ID3D11Query *;
        MKT_NODISCARD auto GetDescription() const -> const rhi::QueryPoolDescription & override;
        MKT_NODISCARD auto Read( core::u32 first, eastl::span<core::u64> values ) const -> bool override;

        ~QueryPool() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        eastl::vector<Microsoft::WRL::ComPtr<ID3D11Query>> mQueries{};
        rhi::QueryPoolDescription mDescription{};
    };
}// namespace mikoto::renderer::d3d11
#endif

#endif// MIKOTO_RENDERER_RHI_D3D11_D3D11_QUERY_POOL_HH
