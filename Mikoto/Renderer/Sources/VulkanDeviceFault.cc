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

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

#include <Core/Types.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Rhi/Vulkan/VulkanDeviceFault.hh>

namespace mikoto::renderer::vulkan {

    // The driver sets the sizes, and the process may already be short on memory.
    static constexpr core::u32 kMaxFaultRecords{ 4096 };
    static constexpr VkDeviceSize kMaxVendorBinaryBytes{ 64 * 1024 * 1024 };

    MKT_NODISCARD static auto GetBoundedText( const char *text, core::usize capacity ) -> eastl::string_view {
        const auto *end{ std::find( text, text + capacity, '\0' ) };
        return { text, static_cast<core::usize>( end - text ) };
    }

    MKT_NODISCARD static auto GetFaultAddressTypeName( VkDeviceFaultAddressTypeEXT type ) -> eastl::string_view {
        switch ( type ) {
            case VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT:
                return "invalid read";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT:
                return "invalid write";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT:
                return "invalid instruction fetch";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_UNKNOWN_EXT:
            case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_INVALID_EXT:
            case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT:
                return "instruction pointer";
            default:
                return "unspecified";
        }
    }

    auto CollectDeviceFault( VkDevice device, bool vendorBinary, eastl::string_view stem, rhi::CrashLog::ReportInfo &info ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !vkGetDeviceFaultInfoEXT ) {
            info.mDetails += "The driver has no fault data (VK_EXT_device_fault).\n";
            return;
        }

        VkDeviceFaultCountsEXT counts{ .sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT };

        if ( const auto result{ vkGetDeviceFaultInfoEXT( device, &counts, nullptr ) }; result != VK_SUCCESS ) {
            info.mDetails += string::Format( "The driver's fault data could not be read ({}).\n", static_cast<core::i32>( result ) );
            return;
        }

        counts.addressInfoCount = std::min( counts.addressInfoCount, kMaxFaultRecords );
        counts.vendorInfoCount = std::min( counts.vendorInfoCount, kMaxFaultRecords );
        counts.vendorBinarySize = vendorBinary ? std::min( counts.vendorBinarySize, kMaxVendorBinaryBytes ) : 0;

        std::vector<VkDeviceFaultAddressInfoEXT> addresses( counts.addressInfoCount );
        std::vector<VkDeviceFaultVendorInfoEXT> vendors( counts.vendorInfoCount );
        std::vector<char> binary( static_cast<core::usize>( counts.vendorBinarySize ) );

        VkDeviceFaultInfoEXT fault{
            .sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT,
            .pAddressInfos = addresses.empty() ? nullptr : addresses.data(),
            .pVendorInfos = vendors.empty() ? nullptr : vendors.data(),
            .pVendorBinaryData = binary.empty() ? nullptr : binary.data(),
        };

        // VK_INCOMPLETE: one of the limits above cut the data short.
        if ( const auto result{ vkGetDeviceFaultInfoEXT( device, &counts, &fault ) }; result != VK_SUCCESS && result != VK_INCOMPLETE ) {
            info.mDetails += string::Format( "The driver's fault data could not be read ({}).\n", static_cast<core::i32>( result ) );
            return;
        }

        addresses.resize( std::min<core::usize>( counts.addressInfoCount, addresses.size() ) );
        vendors.resize( std::min<core::usize>( counts.vendorInfoCount, vendors.size() ) );
        binary.resize( std::min<core::usize>( static_cast<core::usize>( counts.vendorBinarySize ), binary.size() ) );

        const auto description{ GetBoundedText( fault.description, sizeof( fault.description ) ) };

        if ( !addresses.empty() ) {
            info.mFault = string::Format( "{} at 0x{:016x}", GetFaultAddressTypeName( addresses.front().addressType ), addresses.front().reportedAddress );
        }
        else if ( !description.empty() ) {
            info.mFault = eastl::string{ description };
        }

        info.mDetails += string::Format( "Driver's description: {}\n", description );

        for ( const auto &address: addresses ) {
            info.mDetails += string::Format( "  {} at 0x{:016x}, give or take 0x{:x}\n", GetFaultAddressTypeName( address.addressType ),
                address.reportedAddress, address.addressPrecision );
        }

        for ( const auto &vendor: vendors ) {
            info.mDetails += string::Format( "  {}: code 0x{:x}, data 0x{:x}\n", GetBoundedText( vendor.description, sizeof( vendor.description ) ),
                vendor.vendorFaultCode, vendor.vendorFaultData );
        }

        if ( !binary.empty() ) {
            const auto path{ rhi::CrashLog::GetDirectory() / ( std::string{ stem.data(), stem.size() } + ".bin" ) };
            std::ofstream file{ path, std::ios::out | std::ios::binary | std::ios::trunc };
            file.write( binary.data(), static_cast<std::streamsize>( binary.size() ) );
            info.mDetails += string::Format( "Driver's own dump: {}\n", path.filename().string().c_str() );
        }
    }

    auto GetQueueProgress( VkQueue queue, rhi::QueueType type ) -> rhi::CrashLog::QueueProgress {
        MKT_BEGIN_PROFILER();
        rhi::CrashLog::QueueProgress progress{ .mQueue = type };

        if ( !vkGetQueueCheckpointData2NV ) {
            return progress;
        }

        core::u32 count{};
        vkGetQueueCheckpointData2NV( queue, &count, nullptr );
        std::vector<VkCheckpointData2NV> checkpoints( count, VkCheckpointData2NV{ .sType = VK_STRUCTURE_TYPE_CHECKPOINT_DATA_2_NV } );
        vkGetQueueCheckpointData2NV( queue, &count, checkpoints.data() );

        for ( const auto &checkpoint: checkpoints ) {
            const auto marker{ static_cast<rhi::CrashLog::Marker>( reinterpret_cast<std::uintptr_t>( checkpoint.pCheckpointMarker ) ) };

            if ( checkpoint.stage & VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT ) {
                progress.mFinished = marker;
            }
            else if ( checkpoint.stage & VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT ) {
                progress.mStarted = marker;
            }
        }

        return progress;
    }
}// namespace mikoto::renderer::vulkan
