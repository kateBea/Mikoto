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

#ifndef MIKOTO_RENDERER_RHI_D3D12_D3D12_QUERY_POOL_HH
#define MIKOTO_RENDERER_RHI_D3D12_D3D12_QUERY_POOL_HH

#include <Core/Platform.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <Platform/Windows/Windows.hh>

#include <directx/d3d12.h>
#include <wrl.h>

#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/QueryPool.hh>

namespace mikoto::renderer::d3d12 {

    /**
     * Queries of one kind, and the buffer their values are copied to.
     * The command list that writes queries also records the copy, when it closes.
     */
    class QueryPool final : public rhi::IQueryPool {
    public:
        explicit QueryPool( const rhi::QueryPoolDescription& description );

        auto Reset( core::u32 first, core::u32 count ) -> void override;

        /** Copies the values of written queries to the buffer. */
        auto RecordCopy( ID3D12GraphicsCommandList& commands, core::u32 first, core::u32 count ) const -> void;

        /** Where the graphics card writes compacted sizes; Direct3D has no query heap for them. */
        MKT_NODISCARD auto GetSizeBuffer() const -> rhi::BufferHandle;
        MKT_NODISCARD auto GetHeap() const -> ID3D12QueryHeap*;
        MKT_NODISCARD auto GetNativeType() const -> D3D12_QUERY_TYPE;
        MKT_NODISCARD auto GetDescription() const -> const rhi::QueryPoolDescription& override;
        MKT_NODISCARD auto Read( core::u32 first, eastl::span<core::u64> values ) const -> bool override;

        ~QueryPool() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        D3D12_QUERY_TYPE mType{};
        core::u32 mNativeValueCount{ 1 }; /**< Values per query as Direct3D writes them. */

        Microsoft::WRL::ComPtr<ID3D12QueryHeap> mHeap{};
        rhi::BufferHandle mSizeBuffer{};
        Microsoft::WRL::ComPtr<ID3D12Resource> mReadback{};

        rhi::QueryPoolDescription mDescription{};
    };
}// namespace mikoto::renderer::d3d12
#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_QUERY_POOL_HH
