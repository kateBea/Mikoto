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

#ifndef MIKOTO_RENDERER_RHI_D3D12_D3D12_CRASH_DATA_HH
#define MIKOTO_RENDERER_RHI_D3D12_D3D12_CRASH_DATA_HH

#include <Core/Core.hh>
#include <Core/Platform.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <Platform/Windows/Windows.hh>

#include <directx/d3d12.h>

#include <Renderer/Rhi/CrashLog.hh>

namespace mikoto::renderer::d3d12 {

    /**
     * Turns on DRED, D3D12's own record of a crash: what every command list was doing and what lay
     * at a bad address. Before the device is created.
     */
    auto EnableRemovedDeviceData() -> void;

    /** Adds what DRED knows about @p device, lost with @p result. */
    auto CollectRemovedDeviceData( ID3D12Device* device, HRESULT result, rhi::CrashLog::ReportInfo& info ) -> void;
}// namespace mikoto::renderer::d3d12

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_CRASH_DATA_HH
