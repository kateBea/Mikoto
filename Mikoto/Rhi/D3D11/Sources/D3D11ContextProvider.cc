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

#include <Core/Exception.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Rhi/D3D11/D3D11ContextProvider.hh>
#include <Rhi/D3D11/D3D11Device.hh>

namespace mikoto::rhi::d3d11 {

    ContextProvider::ContextProvider( const rhi::ContextProviderCreateInfo& createInfo )
        : mCreateInfo{ createInfo } {
    }

    auto ContextProvider::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( FAILED( CreateDXGIFactory1( IID_PPV_ARGS( &mFactory ) ) ) || FAILED( mFactory->EnumAdapters1( 0, &mAdapter ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "Windows has no GPU Device for Direct3D 11." );
        }
    }

    auto ContextProvider::Shutdown() -> void {
        mAdapter.Reset();
        mFactory.Reset();
    }

    auto ContextProvider::CreateDevice( const rhi::GpuDeviceCreateInfo& createInfo ) -> eastl::unique_ptr<rhi::IGpuDevice> {
        MKT_BEGIN_PROFILER();
        return eastl::make_unique<Device>( *this, createInfo );
    }

    auto ContextProvider::GetGraphicsApi() const -> rhi::GraphicsAPI {
        return mCreateInfo.mApi;
    }

    auto ContextProvider::GetValidationLevel() const -> rhi::ValidationLevel {
        return mCreateInfo.mValidation;
    }

    auto ContextProvider::GetCrashDiagnosticsLevel() const -> rhi::CrashDiagnosticsLevel {
        return mCreateInfo.mCrashDiagnostics;
    }

    auto ContextProvider::GetFactory() const -> IDXGIFactory2* {
        return mFactory.Get();
    }

    auto ContextProvider::GetAdapter() const -> IDXGIAdapter1* {
        return mAdapter.Get();
    }
}// namespace mikoto::rhi::d3d11

#endif
