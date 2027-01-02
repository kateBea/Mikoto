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

#include <Logging/Logger.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Rhi/D3D12/D3D12ContextProvider.hh>
#include <Rhi/D3D12/D3D12CrashData.hh>
#include <Rhi/D3D12/D3D12Device.hh>
#include <Rhi/D3D12/Direct3D12Helpers.hh>

namespace mikoto::rhi::d3d12 {

    ContextProvider::ContextProvider( const rhi::ContextProviderCreateInfo& createInfo )
        : mCreateInfo{ createInfo } {
    }

    auto ContextProvider::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( mCreateInfo.mValidation != rhi::ValidationLevel::eOff ) {
            EnableDebugLayer();
        }

        const UINT flags{ mCreateInfo.mValidation != rhi::ValidationLevel::eOff ? DXGI_CREATE_FACTORY_DEBUG : 0u };
        ThrowIfFailed( CreateDXGIFactory2( flags, IID_PPV_ARGS( &mFactory ) ) );

        if ( mCreateInfo.mCrashDiagnostics != rhi::CrashDiagnosticsLevel::eOff ) {
            EnableRemovedDeviceData();
        }

        QueryAdapters();
    }

    auto ContextProvider::Shutdown() -> void {
        mAdapters.clear();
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

    auto ContextProvider::GetFactory() const -> IDXGIFactory4* {
        return mFactory.Get();
    }

    auto ContextProvider::GetAdapters() const -> eastl::span<const Adapter> {
        return mAdapters;
    }

    auto ContextProvider::EnableDebugLayer() -> void {
        MKT_BEGIN_PROFILER();
        Microsoft::WRL::ComPtr<ID3D12Debug6> debug{};

        // The debug layers come with the Graphics Tools feature of Windows, so they can be missing.
        if ( FAILED( D3D12GetDebugInterface( IID_PPV_ARGS( &debug ) ) ) ) {
            MKT_CORE_LOGGER_WARN( "D3D12 validation was requested, but its debug layer is not installed." );
            mCreateInfo.mValidation = rhi::ValidationLevel::eOff;
            return;
        }

        debug->EnableDebugLayer();
        debug->SetEnableGPUBasedValidation( mCreateInfo.mValidation == rhi::ValidationLevel::eGpuAssisted );
        debug->SetEnableSynchronizedCommandQueueValidation( true );

        // Let validation follow the enhanced texture barriers the command lists record.
        debug->SetForceLegacyBarrierValidation( false );
    }

    auto ContextProvider::QueryAdapters() -> void {
        MKT_BEGIN_PROFILER();
        Microsoft::WRL::ComPtr<IDXGIAdapter1> found{};

        for ( UINT index{}; mFactory->EnumAdapters1( index, &found ) != DXGI_ERROR_NOT_FOUND; ++index ) {
            Adapter adapter{};

            if ( SUCCEEDED( found.As( &adapter.mAdapter ) ) && SUCCEEDED( adapter.mAdapter->GetDesc3( &adapter.mDescription ) ) ) {
                mAdapters.push_back( adapter );
            }
        }
    }
}// namespace mikoto::rhi::d3d12

#endif
