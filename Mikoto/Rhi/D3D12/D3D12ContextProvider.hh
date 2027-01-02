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

#ifndef MIKOTO_RHI_D3_D12_D3_D12_CONTEXT_PROVIDER_HH
#define MIKOTO_RHI_D3_D12_D3_D12_CONTEXT_PROVIDER_HH

#include <EASTL/span.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Platform.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <dxgi1_6.h>
#include <wrl.h>

#include <Rhi/ContextProvider.hh>

namespace mikoto::rhi::d3d12 {

    /** A GPU Device that Windows knows. Whether it does Direct3D 12 is another question. */
    struct Adapter {
        Microsoft::WRL::ComPtr<IDXGIAdapter4> mAdapter{};
        DXGI_ADAPTER_DESC3 mDescription{};
    };

    /** DXGI's factory and its adapters. The debug layer and the crash data are on for every device that follows. */
    class ContextProvider final : public rhi::IContextProvider {
    public:
        explicit ContextProvider( const rhi::ContextProviderCreateInfo& createInfo );

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        MKT_NODISCARD auto CreateDevice( const rhi::GpuDeviceCreateInfo& createInfo ) -> eastl::unique_ptr<rhi::IGpuDevice> override;

        MKT_NODISCARD auto GetGraphicsApi() const -> rhi::GraphicsAPI override;
        MKT_NODISCARD auto GetValidationLevel() const -> rhi::ValidationLevel override;
        MKT_NODISCARD auto GetCrashDiagnosticsLevel() const -> rhi::CrashDiagnosticsLevel override;

        MKT_NODISCARD auto GetFactory() const -> IDXGIFactory4*;

        /** Stays the same until Shutdown, so devices may point into it. */
        MKT_NODISCARD auto GetAdapters() const -> eastl::span<const Adapter>;

        ~ContextProvider() override = default;

    private:
        // [Internal usage]
        auto EnableDebugLayer() -> void;
        auto QueryAdapters() -> void;

    private:
        rhi::ContextProviderCreateInfo mCreateInfo{};
        Microsoft::WRL::ComPtr<IDXGIFactory4> mFactory{};
        eastl::vector<Adapter> mAdapters{};
    };
}// namespace mikoto::rhi::d3d12

#endif

#endif// MIKOTO_RHI_D3_D12_D3_D12_CONTEXT_PROVIDER_HH
