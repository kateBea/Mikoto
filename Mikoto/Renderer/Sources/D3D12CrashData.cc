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

#include <Core/Platform.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <filesystem>

#include <EASTL/algorithm.h>
#include <EASTL/vector.h>

#include <wrl.h>

#include <Core/Types.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Rhi/D3D12/D3D12CrashData.hh>
#include <Renderer/Rhi/D3D12/Direct3D12Helpers.hh>

namespace mikoto::renderer::d3d12 {

    // Lines per command list and per kind of allocation.
    static constexpr core::u32 kMaxLines{ 16 };

    MKT_NODISCARD static auto ToText( const wchar_t* text ) -> eastl::string {
        if ( !text ) {
            return "(unnamed)";
        }

        const auto utf8{ std::filesystem::path{ text }.u8string() };
        return { reinterpret_cast<const char*>( utf8.data() ), utf8.size() };
    }

    MKT_NODISCARD static auto GetOperationName( D3D12_AUTO_BREADCRUMB_OP operation ) -> eastl::string {
        switch ( operation ) {
            case D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT:
                return "begin label";
            case D3D12_AUTO_BREADCRUMB_OP_ENDEVENT:
                return "end label";
            case D3D12_AUTO_BREADCRUMB_OP_DRAWINSTANCED:
                return "DrawInstanced";
            case D3D12_AUTO_BREADCRUMB_OP_DRAWINDEXEDINSTANCED:
                return "DrawIndexedInstanced";
            case D3D12_AUTO_BREADCRUMB_OP_EXECUTEINDIRECT:
                return "ExecuteIndirect";
            case D3D12_AUTO_BREADCRUMB_OP_DISPATCH:
                return "Dispatch";
            case D3D12_AUTO_BREADCRUMB_OP_DISPATCHMESH:
                return "DispatchMesh";
            case D3D12_AUTO_BREADCRUMB_OP_DISPATCHRAYS:
                return "DispatchRays";
            case D3D12_AUTO_BREADCRUMB_OP_BUILDRAYTRACINGACCELERATIONSTRUCTURE:
                return "BuildRaytracingAccelerationStructure";
            case D3D12_AUTO_BREADCRUMB_OP_COPYBUFFERREGION:
                return "CopyBufferRegion";
            case D3D12_AUTO_BREADCRUMB_OP_COPYTEXTUREREGION:
                return "CopyTextureRegion";
            case D3D12_AUTO_BREADCRUMB_OP_COPYRESOURCE:
                return "CopyResource";
            case D3D12_AUTO_BREADCRUMB_OP_CLEARRENDERTARGETVIEW:
                return "ClearRenderTargetView";
            case D3D12_AUTO_BREADCRUMB_OP_CLEARDEPTHSTENCILVIEW:
                return "ClearDepthStencilView";
            case D3D12_AUTO_BREADCRUMB_OP_CLEARUNORDEREDACCESSVIEW:
                return "ClearUnorderedAccessView";
            case D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER:
            case D3D12_AUTO_BREADCRUMB_OP_BARRIER:
                return "Barrier";
            case D3D12_AUTO_BREADCRUMB_OP_PRESENT:
                return "Present";
            default:
                return string::Format( "operation {}", static_cast<core::u32>( operation ) );
        }
    }

    // The label strings DRED kept, by the operation they belong to.
    MKT_NODISCARD static auto GetLabel( const D3D12_AUTO_BREADCRUMB_NODE1& list, core::u32 operation ) -> eastl::string {
        for ( UINT index{}; index < list.BreadcrumbContextsCount; ++index ) {
            if ( list.pBreadcrumbContexts[index].BreadcrumbIndex == operation ) {
                return ToText( list.pBreadcrumbContexts[index].pContextString );
            }
        }

        return {};
    }

    // Describes a list that began and did not end, and names the label it was in.
    static auto DescribeStoppedList( const D3D12_AUTO_BREADCRUMB_NODE1& list, core::u32 done, rhi::CrashLog::ReportInfo& info ) -> void {
        eastl::vector<eastl::string> open{};

        for ( core::u32 operation{}; operation < done; ++operation ) {
            if ( list.pCommandHistory[operation] == D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT ) {
                open.push_back( GetLabel( list, operation ) );
            }
            else if ( list.pCommandHistory[operation] == D3D12_AUTO_BREADCRUMB_OP_ENDEVENT && !open.empty() ) {
                open.pop_back();
            }
        }

        info.mDetails += string::Format( "\nCommand list {} on queue {}: {} of {} operations done\n", ToText( list.pCommandListDebugNameW ),
            ToText( list.pCommandQueueDebugNameW ), done, list.BreadcrumbCount );

        if ( !open.empty() && !open.back().empty() ) {
            info.mPass = open.back();
            info.mDetails += string::Format( "Stopped in: {}\n", open.back() );
        }

        const auto first{ done - eastl::min( done, kMaxLines / 2 ) };
        const auto last{ eastl::min( list.BreadcrumbCount, done + kMaxLines / 2 ) };

        for ( auto operation{ first }; operation < last; ++operation ) {
            info.mDetails += string::Format( "  {}  {} {}\n", operation < done ? "finished" : operation == done ? "RUNNING " : "waiting ",
                GetOperationName( list.pCommandHistory[operation] ), GetLabel( list, operation ) );
        }
    }

    static auto DescribeAllocations( const D3D12_DRED_ALLOCATION_NODE1* node, eastl::string_view title, eastl::string& text ) -> void {
        for ( core::u32 count{}; node && count < kMaxLines; node = node->pNext, ++count ) {
            text += string::Format( "  {}: {}\n", title, ToText( node->ObjectNameW ) );
        }
    }

    auto EnableRemovedDeviceData() -> void {
        MKT_BEGIN_PROFILER();
        Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedDataSettings1> settings{};

        // Windows 10 before 1903 has none.
        if ( FAILED( D3D12GetDebugInterface( IID_PPV_ARGS( &settings ) ) ) ) {
            MKT_CORE_LOGGER_INFO( "D3D12 keeps no crash data on this version of Windows." );
            return;
        }

        settings->SetAutoBreadcrumbsEnablement( D3D12_DRED_ENABLEMENT_FORCED_ON );
        settings->SetBreadcrumbContextEnablement( D3D12_DRED_ENABLEMENT_FORCED_ON );
        settings->SetPageFaultEnablement( D3D12_DRED_ENABLEMENT_FORCED_ON );
    }

    auto CollectRemovedDeviceData( ID3D12Device* device, HRESULT result, rhi::CrashLog::ReportInfo& info ) -> void {
        MKT_BEGIN_PROFILER();
        const auto reason{ device->GetDeviceRemovedReason() };
        info.mFault = GetResultLabel( FAILED( reason ) ? reason : result );

        Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedData1> data{};

        if ( FAILED( device->QueryInterface( IID_PPV_ARGS( &data ) ) ) ) {
            info.mDetails += "D3D12 kept no crash data.\n";
            return;
        }

        D3D12_DRED_PAGE_FAULT_OUTPUT1 fault{};

        if ( SUCCEEDED( data->GetPageFaultAllocationOutput1( &fault ) ) && fault.PageFaultVA != 0 ) {
            info.mFault = string::Format( "Page fault at 0x{:016x}", fault.PageFaultVA );
            info.mDetails += string::Format( "{}\n", info.mFault );
            DescribeAllocations( fault.pHeadExistingAllocationNode, "there now", info.mDetails );
            DescribeAllocations( fault.pHeadRecentFreedAllocationNode, "freed recently", info.mDetails );
        }

        D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 breadcrumbs{};

        if ( FAILED( data->GetAutoBreadcrumbsOutput1( &breadcrumbs ) ) ) {
            return;
        }

        for ( const auto* list{ breadcrumbs.pHeadAutoBreadcrumbNode }; list; list = list->pNext ) {
            const auto done{ list->pLastBreadcrumbValue ? *list->pLastBreadcrumbValue : 0 };

            // None done: it waited behind the one that stopped.
            if ( done > 0 && done < list->BreadcrumbCount ) {
                DescribeStoppedList( *list, done, info );
            }
        }
    }
}// namespace mikoto::renderer::d3d12

#endif
