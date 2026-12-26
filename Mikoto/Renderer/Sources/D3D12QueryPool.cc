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

#include <Renderer/Rhi/D3D12/D3D12QueryPool.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <Renderer/Rhi/D3D12/D3D12Buffer.hh>
#include <Renderer/Rhi/D3D12/D3D12Device.hh>

namespace mikoto::renderer::d3d12 {
    using namespace core;
    using namespace rhi;

    static constexpr u32 kMaximumStream{ 3 };

    /** How Direct3D calls a kind of query, and how many values it writes for one. */
    struct NativeQuery {
        D3D12_QUERY_HEAP_TYPE mHeap{};
        D3D12_QUERY_TYPE mType{};
        u32 mValueCount{ 1 };
    };

    MKT_NODISCARD static auto GetNativeQuery( const QueryPoolDescription& description ) -> NativeQuery {
        switch ( description.mType ) {
            case QueryType::eTimestamp:
                return { D3D12_QUERY_HEAP_TYPE_TIMESTAMP, D3D12_QUERY_TYPE_TIMESTAMP };
            case QueryType::eOcclusion:
                return { D3D12_QUERY_HEAP_TYPE_OCCLUSION, description.mPreciseOcclusion ? D3D12_QUERY_TYPE_OCCLUSION : D3D12_QUERY_TYPE_BINARY_OCCLUSION };
            case QueryType::eMeshShader:
            case QueryType::ePipelineStatistics: {
                // The second version adds the task and mesh shader counters behind the classic ones.
                constexpr u32 kClassicCounters{ sizeof( D3D12_QUERY_DATA_PIPELINE_STATISTICS ) / sizeof( u64 ) };

                if ( description.mStatisticsMask >> kClassicCounters ) {
                    return { D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS1, D3D12_QUERY_TYPE_PIPELINE_STATISTICS1,
                        sizeof( D3D12_QUERY_DATA_PIPELINE_STATISTICS1 ) / sizeof( u64 ) };
                }

                return { D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, kClassicCounters };
            }
            case QueryType::eTransformFeedback:
                if ( description.mStream > kMaximumStream ) {
                    MKT_THROW_RUNTIME_ERROR( "D3D12 stream output index must be in [0, 3]." );
                }

                return { D3D12_QUERY_HEAP_TYPE_SO_STATISTICS, static_cast<D3D12_QUERY_TYPE>( D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0 + description.mStream ),
                    sizeof( D3D12_QUERY_DATA_SO_STATISTICS ) / sizeof( u64 ) };
            default:
                MKT_THROW_RUNTIME_ERROR( "Unsupported D3D12 query type." );
        }
    }

    QueryPool::QueryPool( const QueryPoolDescription& description )
        : mDescription{ description } {
    }

    auto QueryPool::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mDescription = ResolveQueryPool( mDescription, mDevice->GetQueryCapabilities( mDescription.mType, mDescription.mQueue ) );

        auto* device{ core::checked_cast<Device*>( mDevice )->GetDevice() };

        if ( mDescription.mType == QueryType::eCompactedSize ) {
            mSizeBuffer = mDevice->CreateBuffer( BufferCreateDescription{}
                .SetName( "Compacted Sizes" )
                .SetByteSize( usize{ mDescription.mCount } * sizeof( u64 ) )
                .SetResourceType( ResourceType::eRawBuffer_UAV )
                .SetBufferUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopySource ) );
        }
        else {
            const auto native{ GetNativeQuery( mDescription ) };
            mType = native.mType;
            mNativeValueCount = native.mValueCount;

            const D3D12_QUERY_HEAP_DESC heap{
                .Type = native.mHeap,
                .Count = mDescription.mCount,
            };
            ThrowIfFailed( device->CreateQueryHeap( &heap, IID_PPV_ARGS( &mHeap ) ) );
        }

        D3D12_HEAP_PROPERTIES properties{};
        properties.Type = D3D12_HEAP_TYPE_READBACK;
        properties.CreationNodeMask = properties.VisibleNodeMask = 1;

        D3D12_RESOURCE_DESC1 buffer{};
        buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width = u64{ mDescription.mCount } * mNativeValueCount * sizeof( u64 );
        buffer.Height = 1;
        buffer.DepthOrArraySize = buffer.MipLevels = 1;
        buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        Microsoft::WRL::ComPtr<ID3D12Device10> enhancedDevice{};
        ThrowIfFailed( device->QueryInterface( IID_PPV_ARGS( &enhancedDevice ) ) );
        ThrowIfFailed( enhancedDevice->CreateCommittedResource3( &properties, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, nullptr, 0, nullptr, IID_PPV_ARGS( &mReadback ) ) );

        mIsAllocated = true;
    }

    auto QueryPool::Destroy() -> void {
        mReadback.Reset();
        mHeap.Reset();
        mSizeBuffer.Reset();
        mIsAllocated = false;
    }

    QueryPool::~QueryPool() {
        Destroy();
    }

    auto QueryPool::Reset( const u32 first, const u32 count ) -> void {
        // Direct3D writes over old values.
        ValidateQueries( mDescription, first, count );
    }

    auto QueryPool::RecordCopy( ID3D12GraphicsCommandList& commands, const u32 first, const u32 count ) const -> void {
        if ( mSizeBuffer ) {
            const auto offset{ u64{ first } * sizeof( u64 ) };
            commands.CopyBufferRegion( mReadback.Get(), offset, *core::checked_cast<const Buffer*>( mSizeBuffer.GetPtr() ), offset, u64{ count } * sizeof( u64 ) );
            return;
        }

        commands.ResolveQueryData( mHeap.Get(), mType, first, count, mReadback.Get(), u64{ first } * mNativeValueCount * sizeof( u64 ) );
    }

    auto QueryPool::GetSizeBuffer() const -> BufferHandle {
        return mSizeBuffer;
    }

    auto QueryPool::GetHeap() const -> ID3D12QueryHeap* {
        return mHeap.Get();
    }

    auto QueryPool::GetNativeType() const -> D3D12_QUERY_TYPE {
        return mType;
    }

    auto QueryPool::GetDescription() const -> const QueryPoolDescription& {
        return mDescription;
    }

    auto QueryPool::Read( const u32 first, const eastl::span<u64> values ) const -> bool {
        MKT_BEGIN_PROFILER();
        const auto count{ static_cast<u32>( values.size() / GetValueCount( mDescription ) ) };
        ValidateQueries( mDescription, first, count );

        const D3D12_RANGE range{
            .Begin = usize{ first } * mNativeValueCount * sizeof( u64 ),
            .End = usize{ first + count } * mNativeValueCount * sizeof( u64 ),
        };

        void* mapped{};
        ThrowIfFailed( mReadback->Map( 0, &range, &mapped ) );

        const auto* source{ static_cast<const u64*>( mapped ) + usize{ first } * mNativeValueCount };
        const bool isSelective{ mDescription.mType == QueryType::ePipelineStatistics || mDescription.mType == QueryType::eMeshShader };
        auto* value{ values.data() };

        for ( u32 query{}; query < count; ++query ) {
            for ( u32 index{}; index < mNativeValueCount; ++index, ++source ) {
                if ( !isSelective || mDescription.mStatisticsMask & ( u64{ 1 } << index ) ) {
                    *value++ = *source;
                }
            }
        }

        constexpr D3D12_RANGE kNothingWritten{};
        mReadback->Unmap( 0, &kNothingWritten );

        // No structure is empty: a zero was not written yet.
        return mDescription.mType != QueryType::eCompactedSize || eastl::find( values.begin(), values.end(), u64{} ) == values.end();
    }
}// namespace mikoto::renderer::d3d12
#endif
