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
#include <Core/Profiler.hh>

#include <Renderer/Rhi/D3D11/D3D11QueryPool.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <Renderer/Rhi/D3D11/D3D11Device.hh>

namespace mikoto::renderer::d3d11 {

    QueryPool::QueryPool( const rhi::QueryPoolDescription &description )
        : mDescription{ description } {
    }

    QueryPool::~QueryPool() {
        Destroy();
    }

    auto QueryPool::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mDescription = rhi::ResolveQueryPool( mDescription, mDevice->GetQueryCapabilities( mDescription.mType, mDescription.mQueue ) );
        mQueries.resize( mDescription.mCount );

        constexpr D3D11_QUERY_DESC kTimestamp{ .Query = D3D11_QUERY_TIMESTAMP };
        auto *device{ core::checked_cast<Device *>( mDevice ) };

        for ( auto &query: mQueries ) {
            if ( FAILED( device->GetDevice()->CreateQuery( &kTimestamp, &query ) ) ) {
                MKT_THROW_RUNTIME_ERROR( "A D3D11 timestamp query could not be created." );
            }
        }

        mIsAllocated = true;
    }

    auto QueryPool::Destroy() -> void {
        mQueries.clear();
        mIsAllocated = false;
    }

    auto QueryPool::Reset( const core::u32 first, const core::u32 count ) -> void {
        // Ending a query again discards its old value.
        rhi::ValidateQueries( mDescription, first, count );
    }

    auto QueryPool::GetQuery( const core::u32 index ) const -> ID3D11Query * {
        return mQueries[index].Get();
    }

    auto QueryPool::GetDescription() const -> const rhi::QueryPoolDescription & {
        return mDescription;
    }

    auto QueryPool::Read( const core::u32 first, const eastl::span<core::u64> values ) const -> bool {
        MKT_BEGIN_PROFILER();
        rhi::ValidateQueries( mDescription, first, static_cast<core::u32>( values.size() ) );
        auto *queue{ core::checked_cast<Queue *>( mDevice->GetQueue( mDescription.mQueue ) ) };

        for ( core::usize index{}; index < values.size(); ++index ) {
            if ( !queue->ReadQuery( mQueries[first + index].Get(), &values[index], sizeof( core::u64 ) ) ) {
                return false;
            }
        }

        return true;
    }
}// namespace mikoto::renderer::d3d11
#endif
