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

#include <Renderer/Rhi/Vulkan/VulkanDevice.hh>
#include <Renderer/Rhi/Vulkan/VulkanQueryPool.hh>

// https://nikitablack.github.io/post/how_to_use_vulkan_timestamp_queries/

namespace mikoto::renderer::vulkan {
    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    MKT_NODISCARD static auto GetNativeQueryType( const QueryType type ) -> VkQueryType {
        switch ( type ) {
            case QueryType::eTimestamp:
                return VK_QUERY_TYPE_TIMESTAMP;
            case QueryType::eOcclusion:
                return VK_QUERY_TYPE_OCCLUSION;
            case QueryType::ePipelineStatistics:
                return VK_QUERY_TYPE_PIPELINE_STATISTICS;
            case QueryType::eCompactedSize:
                return VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR;
            default:
                MKT_THROW_RUNTIME_ERROR( "Unsupported Vulkan query type." );
        }
    }

    QueryPool::QueryPool( const QueryPoolDescription& description )
        : mDescription{ description } {
    }

    auto QueryPool::SetDebugName( const eastl::string_view name ) -> void {
        if ( !mDevice || !mPool || name.empty() ) {
            return;
        }

        mDebugName = name;
        core::checked_cast<Device*>( mDevice )->SetDebugName( VK_OBJECT_TYPE_QUERY_POOL, core::rc_cast<core::u64>( mPool ), mDebugName );
    }

    auto QueryPool::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        mDescription = ResolveQueryPool( mDescription, mDevice->GetQueryCapabilities( mDescription.mType, mDescription.mQueue ) );

        VkQueryPoolCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
            .queryType = GetNativeQueryType( mDescription.mType ),
            .queryCount = mDescription.mCount,
        };

        if ( mDescription.mType == QueryType::ePipelineStatistics ) {
            // The indices of PipelineStatistic are Vulkan's bits.
            info.pipelineStatistics = static_cast<VkQueryPipelineStatisticFlags>( mDescription.mStatisticsMask );
        }

        MKT_VK_CHECK( vkCreateQueryPool( core::checked_cast<Device*>( mDevice )->GetDevice(), &info, nullptr, &mPool ) );

        mIsAllocated = true;
        Reset( 0, mDescription.mCount );
    }

    auto QueryPool::Destroy() -> void {
        if ( mPool ) {
            vkDestroyQueryPool( core::checked_cast<Device*>( mDevice )->GetDevice(), mPool, nullptr );
            mPool = VK_NULL_HANDLE;
        }

        mIsAllocated = false;
    }

    QueryPool::~QueryPool() {
        Destroy();
    }

    auto QueryPool::Reset( const core::u32 first, const core::u32 count ) -> void {
        ValidateQueries( mDescription, first, count );
        vkResetQueryPool( core::checked_cast<Device*>( mDevice )->GetDevice(), mPool, first, count );
    }

    auto QueryPool::GetPool() const -> VkQueryPool {
        return mPool;
    }

    auto QueryPool::GetDescription() const -> const QueryPoolDescription& {
        return mDescription;
    }

    auto QueryPool::Read( const core::u32 first, const eastl::span<core::u64> values ) const -> bool {
        MKT_BEGIN_PROFILER();
        const auto valueCount{ GetValueCount( mDescription ) };
        const auto count{ static_cast<core::u32>( values.size() / valueCount ) };
        ValidateQueries( mDescription, first, count );

        auto* device{ core::checked_cast<Device*>( mDevice ) };
        const auto stride{ core::usize{ valueCount } * sizeof( core::u64 ) };
        const auto result{ vkGetQueryPoolResults( device->GetDevice(), mPool, first, count,
            stride * count, values.data(), stride, VK_QUERY_RESULT_64_BIT ) };

        if ( result == VK_NOT_READY ) {
            return false;
        }

        device->ReportDeviceFault( result, "vkGetQueryPoolResults" );
        MKT_VK_CHECK( result );
        return true;
    }
}// namespace mikoto::renderer::vulkan
