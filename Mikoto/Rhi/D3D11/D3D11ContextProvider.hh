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

#ifndef MIKOTO_RHI_D3_D11_D3_D11_CONTEXT_PROVIDER_HH
#define MIKOTO_RHI_D3_D11_D3_D11_CONTEXT_PROVIDER_HH

#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Platform.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Platform/Windows/Windows.hh>

#include <dxgi1_2.h>
#include <wrl.h>

#include <Rhi/ContextProvider.hh>

namespace mikoto::rhi::d3d11 {

    /** DXGI's factory and its first adapter, the one Windows prefers for this application. */
    class ContextProvider final : public rhi::IContextProvider {
    public:
        explicit ContextProvider( const rhi::ContextProviderCreateInfo& createInfo );

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        MKT_NODISCARD auto CreateDevice( const rhi::GpuDeviceCreateInfo& createInfo ) -> eastl::unique_ptr<rhi::IGpuDevice> override;

        MKT_NODISCARD auto GetGraphicsApi() const -> rhi::GraphicsAPI override;
        MKT_NODISCARD auto GetValidationLevel() const -> rhi::ValidationLevel override;
        MKT_NODISCARD auto GetCrashDiagnosticsLevel() const -> rhi::CrashDiagnosticsLevel override;

        MKT_NODISCARD auto GetFactory() const -> IDXGIFactory2*;
        MKT_NODISCARD auto GetAdapter() const -> IDXGIAdapter1*;

        ~ContextProvider() override = default;

    private:
        rhi::ContextProviderCreateInfo mCreateInfo{};
        Microsoft::WRL::ComPtr<IDXGIFactory2> mFactory{};
        Microsoft::WRL::ComPtr<IDXGIAdapter1> mAdapter{};
    };
}// namespace mikoto::rhi::d3d11

#endif

#endif// MIKOTO_RHI_D3_D11_D3_D11_CONTEXT_PROVIDER_HH
