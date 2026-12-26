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


#include <Core/Core.hh>
#include <Core/Platform.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/AdapterClocks.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <windows.h>
#endif

namespace mikoto::renderer::rhi {
    using namespace core;

#if defined( MIKOTO_PLATFORM_WINDOWS )
    // The part of d3dkmthk.h that is needed here. Declared again, because which of it the header shows depends on
    // the Windows version that the program is built for.
    // https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/nf-d3dkmthk-d3dkmtqueryadapterinfo
    namespace kernel {
        enum class AdapterInfo : u32 {
            eNodePerformance = 61,   /**< KMTQAITYPE_NODEPERFDATA, since Windows 10 1803 */
            eAdapterPerformance = 62 /**< KMTQAITYPE_ADAPTERPERFDATA */
        };

        struct OpenAdapterFromLuid {
            LUID mLuid{};
            u32 mAdapter{};
        };

        struct CloseAdapter {
            u32 mAdapter{};
        };

        struct QueryAdapterInfo {
            u32 mAdapter{};
            AdapterInfo mType{};
            void *mData{};
            u32 mSize{};
        };

        /** D3DKMT_NODE_PERFDATA. The first node is the engine that draws. */
        struct NodePerformance {
            u32 mNode{};
            u32 mPhysicalAdapter{};
            u64 mFrequency{}; /**< Hertz. */
            u64 mMaxFrequency{};
            u64 mMaxFrequencyOverclocked{};
            u32 mVoltage{};
            u32 mMaxVoltage{};
            u32 mMaxVoltageOverclocked{};
            u64 mMaxTransitionLatency{};
            u64 mReserved{};
        };

        /** D3DKMT_ADAPTER_PERFDATA. */
        struct AdapterPerformance {
            u32 mPhysicalAdapter{};
            u64 mMemoryFrequency{}; /**< Hertz. */
            u64 mMaxMemoryFrequency{};
            u64 mMaxMemoryFrequencyOverclocked{};
            u64 mMemoryBandwidth{};
            u64 mPcieBandwidth{};
            u32 mFanRpm{};
            u32 mPower{};
            u32 mTemperature{};
            u8 mPowerStateOverride{};
        };
    }// namespace kernel

    // They come from the system's own library, which every program with a window has loaded.
    template<typename Argument>
    MKT_NODISCARD static auto CallKernel( const cstr function, Argument &argument ) -> bool {
        using Function = LONG( WINAPI * )( Argument * );
        const auto library{ GetModuleHandleW( L"gdi32.dll" ) };
        const auto call{ library ? reinterpret_cast<Function>( reinterpret_cast<void *>( GetProcAddress( library, function ) ) ) : nullptr };

        return call && call( &argument ) >= 0;
    }

    template<typename Data>
    MKT_NODISCARD static auto QueryAdapter( const u32 adapter, const kernel::AdapterInfo type, Data &data, const u32 size = static_cast<u32>( sizeof( Data ) ) ) -> bool {
        kernel::QueryAdapterInfo query{
            .mAdapter = adapter,
            .mType = type,
            .mData = &data,
            .mSize = size,
        };

        return CallKernel( "D3DKMTQueryAdapterInfo", query );
    }

    auto AdapterClocks::Open( const u64 luid ) -> void {
        Close();

        kernel::OpenAdapterFromLuid request{ .mLuid = {
            .LowPart = static_cast<DWORD>( luid ),
            .HighPart = static_cast<LONG>( luid >> 32 ),
        } };

        if ( CallKernel( "D3DKMTOpenAdapterFromLuid", request ) ) {
            mAdapter = request.mAdapter;
        }
    }

    auto AdapterClocks::Close() -> void {
        if ( mAdapter != 0 ) {
            kernel::CloseAdapter request{ .mAdapter = mAdapter };
            ( void )CallKernel( "D3DKMTCloseAdapter", request );
            mAdapter = 0;
        }
    }

    auto AdapterClocks::Read() const -> GpuClocks {
        constexpr f32 kMegahertzPerHertz{ 1e-6f };
        GpuClocks clocks{};

        if ( mAdapter == 0 ) {
            return clocks;
        }

        // Older versions of Windows know the first of the two without its last field.
        constexpr u32 kFirstNodeSize{ offsetof( kernel::NodePerformance, mReserved ) };
        kernel::NodePerformance node{};
        kernel::AdapterPerformance adapter{};

        if ( QueryAdapter( mAdapter, kernel::AdapterInfo::eNodePerformance, node ) ||
             QueryAdapter( mAdapter, kernel::AdapterInfo::eNodePerformance, node, kFirstNodeSize ) ) {
            clocks.mCore = static_cast<f32>( node.mFrequency ) * kMegahertzPerHertz;
        }

        if ( QueryAdapter( mAdapter, kernel::AdapterInfo::eAdapterPerformance, adapter ) ) {
            clocks.mMemory = static_cast<f32>( adapter.mMemoryFrequency ) * kMegahertzPerHertz;
        }

        return clocks;
    }
#else
    auto AdapterClocks::Open( u64 ) -> void {
    }

    auto AdapterClocks::Close() -> void {
    }

    auto AdapterClocks::Read() const -> GpuClocks {
        return {};
    }
#endif

    AdapterClocks::~AdapterClocks() {
        Close();
    }
}// namespace mikoto::renderer::rhi
