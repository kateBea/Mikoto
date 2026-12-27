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

#include <EASTL/algorithm.h>

#include <Core/Exception.hh>

#include <Memory/Allocator.hh>

#include <Renderer/Rhi/Vulkan/VulkanDevice.hh>
#include <Renderer/Rhi/Vulkan/VulkanOpacityMicromap.hh>

namespace mikoto::renderer::vulkan {
    using namespace core;
    using namespace rhi;

    // Upload buffers cannot be empty; a geometry with only special indices still has its indices.
    static constexpr usize kMinimumUploadBytes{ 16 };

    // Where the inputs of a build may start.
    // https://docs.vulkan.org/refpages/latest/refpages/source/VkMicromapBuildInfoEXT.html
    static constexpr usize kInputAlignment{ 256 };

    OpacityMicromap::OpacityMicromap( const OpacityMicromapCreateDescription &description )
        : mCreationDescription{ description } {
        mResourceType = ResourceType::eRayTracingAccelStruct;
    }

    OpacityMicromap::~OpacityMicromap() {
        Destroy();
    }

    auto OpacityMicromap::SetBuildRecorded( const bool isBuildRecorded ) -> void {
        mIsBuildRecorded = isBuildRecorded;
    }

    auto OpacityMicromap::IsBuildRecorded() const -> bool {
        return mIsBuildRecorded;
    }

    auto OpacityMicromap::GetHandle() const -> VkMicromapEXT {
        return mMicromap;
    }

    auto OpacityMicromap::GetBuildInfo() const -> const VkMicromapBuildInfoEXT & {
        return mBuildInfo;
    }

    auto OpacityMicromap::GetBuildScratchSize() const -> VkDeviceSize {
        return mBuildScratchSize;
    }

    auto OpacityMicromap::GetIndexAddress() const -> VkDeviceAddress {
        return mIndexAddress;
    }

    auto OpacityMicromap::GetTriangleUsageCounts() const -> const eastl::vector<VkMicromapUsageEXT> & {
        return mTriangleUsageCounts;
    }

    // One more use of a ( level, format ) pair in a histogram.
    static auto CountUsage( eastl::vector<VkMicromapUsageEXT> &counts, const OpacityMicromapTriangle &micromap ) -> void {
        const auto format{ as<u32>( micromap.mFormat ) };
        auto usage{ eastl::find_if( counts.begin(), counts.end(), [&]( const VkMicromapUsageEXT &entry ) {
            return entry.subdivisionLevel == micromap.mSubdivisionLevel && entry.format == format;
        } ) };

        if ( usage == counts.end() ) {
            counts.push_back( VkMicromapUsageEXT{ .count = 0, .subdivisionLevel = micromap.mSubdivisionLevel, .format = format } );
            usage = counts.end() - 1;
        }

        ++usage->count;
    }

    // The first aligned place in a buffer.
    MKT_NODISCARD static auto GetInputAddress( BufferHandle buffer ) -> DeviceAddress {
        return memory::AlignUp( buffer->GetGpuDeviceAddress(), DeviceAddress{ kInputAlignment } );
    }

    auto OpacityMicromap::Upload( const eastl::string_view name, const void *data, const usize size, const BufferUsageFlags usage ) -> BufferHandle {
        auto buffer{ mDevice->CreateBuffer( BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( eastl::max( size, kMinimumUploadBytes ) + kInputAlignment )
            .SetHeapType( HeapType::eUpload )
            .SetResourceType( ResourceType::eRawBuffer_SRV )
            .SetBufferUsage( usage ) ) };

        if ( size ) {
            auto uploadCommands{ mDevice->CreateCommandList( QueueType::eTransfer ) };
            uploadCommands->Write( buffer.GetPtr(), GetInputAddress( buffer ) - buffer->GetGpuDeviceAddress(), data, size );
        }

        return buffer;
    }

    auto OpacityMicromap::Initialize() -> void {
        auto &device{ *static_cast<Device *>( mDevice ) };
        const auto &micromaps{ mCreationDescription.mMicromaps };
        const auto &indices{ mCreationDescription.mIndices };

        // The geometry's per-triangle indices are an acceleration-structure build input.
        mIndexBuffer = Upload( "Opacity Micromap Indices", indices.data(), indices.size() * sizeof( i32 ), BufferUsageFlagsBits::AccelStructureBuildInput );
        mIndexAddress = GetInputAddress( mIndexBuffer );

        if ( micromaps.empty() ) {
            mIsBuildRecorded = true;
            mIsAllocated = true;
            return;
        }

        for ( const auto &micromap: micromaps ) {
            CountUsage( mUsageCounts, micromap );
        }

        for ( const auto index: indices ) {
            if ( index >= 0 ) {
                CountUsage( mTriangleUsageCounts, micromaps[as<usize>( index )] );
            }
        }

        // OpacityMicromapTriangle has VkMicromapTriangleEXT's layout: offset, level, format.
        const auto &states{ mCreationDescription.mStates };
        mStateBuffer = Upload( "Opacity Micromap States", states.data(), states.size(), BufferUsageFlagsBits::MicromapBuildInput );
        mTriangleBuffer = Upload( "Opacity Micromap Triangles", micromaps.data(), micromaps.size() * sizeof( OpacityMicromapTriangle ),
            BufferUsageFlagsBits::MicromapBuildInput );

        mBuildInfo = VkMicromapBuildInfoEXT{ VK_STRUCTURE_TYPE_MICROMAP_BUILD_INFO_EXT };
        mBuildInfo.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT;
        mBuildInfo.flags = VK_BUILD_MICROMAP_PREFER_FAST_TRACE_BIT_EXT;
        mBuildInfo.mode = VK_BUILD_MICROMAP_MODE_BUILD_EXT;
        mBuildInfo.usageCountsCount = as<u32>( mUsageCounts.size() );
        mBuildInfo.pUsageCounts = mUsageCounts.data();
        mBuildInfo.data.deviceAddress = GetInputAddress( mStateBuffer );
        mBuildInfo.triangleArray.deviceAddress = GetInputAddress( mTriangleBuffer );
        mBuildInfo.triangleArrayStride = sizeof( VkMicromapTriangleEXT );

        VkMicromapBuildSizesInfoEXT sizes{ VK_STRUCTURE_TYPE_MICROMAP_BUILD_SIZES_INFO_EXT };
        vkGetMicromapBuildSizesEXT( device.GetDevice(), VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &mBuildInfo, &sizes );

        mBuildScratchSize = sizes.buildScratchSize;
        mStorageBuffer = mDevice->CreateBuffer( BufferCreateDescription{}
            .SetName( mCreationDescription.mName.empty() ? eastl::string_view{ "Opacity Micromap" } : eastl::string_view{ mCreationDescription.mName } )
            .SetByteSize( sizes.micromapSize )
            .SetResourceType( ResourceType::eRawBuffer_SRV )
            .SetBufferUsage( BufferUsageFlagsBits::MicromapStorage ) );

        VkMicromapCreateInfoEXT createInfo{ VK_STRUCTURE_TYPE_MICROMAP_CREATE_INFO_EXT };
        createInfo.buffer = mStorageBuffer->GetNativeHandle( ObjectType::Vk_Buffer );
        createInfo.size = sizes.micromapSize;
        createInfo.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT;

        if ( vkCreateMicromapEXT( device.GetDevice(), &createInfo, nullptr, &mMicromap ) != VK_SUCCESS ) {
            MKT_THROW_RUNTIME_ERROR( "Vulkan opacity micromap creation failed." );
        }

        mBuildInfo.dstMicromap = mMicromap;
        mIsAllocated = true;
    }

    auto OpacityMicromap::Destroy() -> void {
        if ( mMicromap ) {
            vkDestroyMicromapEXT( static_cast<Device *>( mDevice )->GetDevice(), mMicromap, nullptr );
            mMicromap = VK_NULL_HANDLE;
        }

        mStorageBuffer.Reset();
        mStateBuffer.Reset();
        mTriangleBuffer.Reset();
        mIndexBuffer.Reset();
        mIsAllocated = false;
    }
}// namespace mikoto::renderer::vulkan
