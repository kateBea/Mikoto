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
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <Logging/Logger.hh>
#include <Renderer/Rhi/Vulkan/VulkanDeviceFault.hh>

namespace mikoto::renderer::vulkan {
    // Crash reporting must remain bounded even if the driver supplies an unusually
    // large dump while the process is already under memory pressure. VK_INCOMPLETE
    // and the requested/written sizes remain in the report when a limit is reached.
    static constexpr uint32_t kMaximumFaultRecords{ 4096 };
    static constexpr VkDeviceSize kMaximumVendorBinaryBytes{ 64 * 1024 * 1024 };

    MKT_NODISCARD static auto GetBoundedText( const char *text, size_t capacity ) -> std::string_view {
        const auto *end{ std::find( text, text + capacity, '\0' ) };
        return { text, static_cast<size_t>( end - text ) };
    }

    MKT_NODISCARD static auto GetFaultAddressTypeName( VkDeviceFaultAddressTypeEXT type ) -> const char * {
        switch ( type ) {
            case VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT:
                return "Invalid read";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT:
                return "Invalid write";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT:
                return "Invalid instruction fetch";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_UNKNOWN_EXT:
                return "Instruction pointer (unknown)";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_INVALID_EXT:
                return "Instruction pointer (invalid)";
            case VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT:
                return "Instruction pointer (fault)";
            default:
                return "Unspecified";
        }
    }

    MKT_NODISCARD static auto GetPathText( const std::filesystem::path &path ) -> std::string {
        // Keep Unicode Windows paths intact. path.string() uses the active narrow
        // code page and can throw after the report was successfully written.
        const auto utf8{ path.u8string() };
        return { reinterpret_cast<const char *>( utf8.data() ), utf8.size() };
    }

    auto DeviceFaultReporter::Initialize( VkDevice device, const VkPhysicalDeviceProperties &properties,
        PFN_vkGetDeviceFaultInfoEXT query, bool vendorBinaryEnabled,
        const std::filesystem::path &directory ) -> void {
        mDevice = device;
        mProperties = properties;
        mQuery = query;
        mVendorBinaryEnabled = vendorBinaryEnabled;
        mDirectory = directory;
        mDeviceLost.store( false, std::memory_order_release );
    }

    auto DeviceFaultReporter::GetReportDirectory() -> std::filesystem::path {
#if defined( _WIN32 )
        // No project may be open when device loss occurs. Use a per-user directory
        // independent of the executable's working directory and project lifetime.
        if ( const auto *localAppData{ _wgetenv( L"LOCALAPPDATA" ) }; localAppData && *localAppData ) {
            return std::filesystem::path{ localAppData } / L"Mikoto" / L"CrashReports";
        }
#else
        if ( const auto *stateHome{ std::getenv( "XDG_STATE_HOME" ) }; stateHome && *stateHome ) {
            return std::filesystem::path{ stateHome } / "Mikoto" / "CrashReports";
        }
#endif
        return std::filesystem::temp_directory_path() / "Mikoto" / "CrashReports";
    }

    auto DeviceFaultReporter::IsDeviceLost() const noexcept -> bool {
        return mDeviceLost.load( std::memory_order_acquire );
    }

    auto DeviceFaultReporter::WaitForReport() -> void {
        const std::lock_guard lock{ mReportMutex };
    }

    auto DeviceFaultReporter::Report( VkResult result, const char *operation,
        const std::source_location &location ) noexcept -> void {
        if ( result != VK_ERROR_DEVICE_LOST ) {
            return;
        }

        try {
            const std::lock_guard lock{ mReportMutex };
            // Several queues/fences can observe the same asynchronous failure.
            // Serialize collection with teardown and query only this lost device.
            if ( mDeviceLost.exchange( true, std::memory_order_acq_rel ) ) {
                return;
            }
            WriteReport( operation, location );
        } catch ( ... ) {
            // Diagnostics must never replace the original Vulkan exception, even
            // when allocation, filesystem access or the normal logger also fails.
            std::fputs( "Mikoto: could not finish the Vulkan device-fault report.\n", stderr );
        }
    }

    auto DeviceFaultReporter::WriteReport( const char *operation, const std::source_location &location ) -> void {
        const auto now{ std::chrono::system_clock::now() };
        const auto timestamp{ std::chrono::duration_cast<std::chrono::microseconds>( now.time_since_epoch() ).count() };
        const auto date{ std::chrono::system_clock::to_time_t( now ) };
        std::tm utc{};
#if defined( _WIN32 )
        gmtime_s( &utc, &date );
#else
        gmtime_r( &date, &utc );
#endif

        auto directory{ mDirectory.empty() ? GetReportDirectory() : mDirectory };
        std::error_code error{};
        std::filesystem::create_directories( directory, error );
        if ( error ) {
            // A read-only profile should not prevent a report in the OS temp area.
            directory = std::filesystem::temp_directory_path() / "Mikoto" / "CrashReports";
            std::filesystem::create_directories( directory );
        }

        // Include device identity so simultaneous failures from separate logical
        // devices cannot overwrite each other's report within the same microsecond.
        const auto stem{ "VulkanDeviceFault-" + std::to_string( timestamp ) + "-" +
            std::to_string( reinterpret_cast<uintptr_t>( mDevice ) ) };
        const auto path{ directory / ( stem + ".txt" ) };
        std::ofstream report{ path, std::ios::out | std::ios::trunc };
        if ( !report ) {
            throw std::runtime_error{ "Cannot open Vulkan device-fault report" };
        }

        report << "Mikoto Vulkan GPU crash report\n"
               << "UTC: " << std::put_time( &utc, "%Y-%m-%d %H:%M:%S" ) << '\n'
               << "Result: VK_ERROR_DEVICE_LOST\n"
               << "Observed at: " << operation << '\n'
               << "Source: " << location.file_name() << ':' << location.line() << '\n'
               << "Function: " << location.function_name() << '\n'
               << "Host thread: " << std::this_thread::get_id() << '\n'
               << "Device: " << GetBoundedText( mProperties.deviceName, sizeof( mProperties.deviceName ) ) << '\n'
               << "Vendor ID: 0x" << std::hex << mProperties.vendorID << '\n'
               << "Device ID: 0x" << mProperties.deviceID << '\n'
               << "Driver version (raw): 0x" << mProperties.driverVersion << std::dec << '\n'
               << "Vulkan API: " << VK_API_VERSION_MAJOR( mProperties.apiVersion ) << '.'
               << VK_API_VERSION_MINOR( mProperties.apiVersion ) << '.' << VK_API_VERSION_PATCH( mProperties.apiVersion ) << '\n'
               << "VK_EXT_device_fault enabled: " << ( mQuery ? "yes" : "no" ) << '\n'
               << "Vendor binary enabled: " << ( mVendorBinaryEnabled ? "yes" : "no" ) << "\n\n"
               << "GPU failures are asynchronous: the observing operation is not necessarily the faulty draw/pass.\n"
               << "Fault addresses and their precision do not identify a Slang source line on their own.\n\n";

        // Keep basic metadata if allocating/querying vendor data fails afterwards.
        report.flush();

        if ( !mQuery ) {
            report << "Detailed fault data unavailable: extension/feature unsupported or not enabled.\n";
        } else {
            // Based on Khronos' sample; unlike the sample, persist diagnostics for
            // failures during startup too, and query the description even with no arrays.
            // https://docs.vulkan.org/samples/latest/samples/extensions/device_fault/README.html
            // Count queries are stable after loss. Clamp allocations, pass capacities
            // into the second call and consume only the returned written counts.
            // https://docs.vulkan.org/refpages/latest/refpages/source/vkGetDeviceFaultInfoEXT.html
            VkDeviceFaultCountsEXT counts{ .sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT };
            const auto countResult{ mQuery( mDevice, &counts, nullptr ) };
            report << "Fault count query VkResult: " << countResult << '\n';

            if ( countResult == VK_SUCCESS ) {
                report << "Requested address records: " << counts.addressInfoCount << '\n'
                       << "Requested vendor records: " << counts.vendorInfoCount << '\n'
                       << "Requested vendor binary bytes: " << counts.vendorBinarySize << '\n';

                counts.addressInfoCount = std::min( counts.addressInfoCount, kMaximumFaultRecords );
                counts.vendorInfoCount = std::min( counts.vendorInfoCount, kMaximumFaultRecords );
                counts.vendorBinarySize = mVendorBinaryEnabled ? std::min( counts.vendorBinarySize, kMaximumVendorBinaryBytes ) : 0;
                std::vector<VkDeviceFaultAddressInfoEXT> addresses( counts.addressInfoCount );
                std::vector<VkDeviceFaultVendorInfoEXT> vendors( counts.vendorInfoCount );
                std::vector<char> binary( static_cast<size_t>( counts.vendorBinarySize ) );
                VkDeviceFaultInfoEXT info{
                    .sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT,
                    .pAddressInfos = addresses.empty() ? nullptr : addresses.data(),
                    .pVendorInfos = vendors.empty() ? nullptr : vendors.data(),
                    .pVendorBinaryData = binary.empty() ? nullptr : binary.data(),
                };

                const auto queryResult{ mQuery( mDevice, &counts, &info ) };
                report << "Fault detail query VkResult: " << queryResult << '\n';
                if ( queryResult == VK_SUCCESS || queryResult == VK_INCOMPLETE ) {
                    report << "Description: " << GetBoundedText( info.description, sizeof( info.description ) ) << '\n';
                    if ( queryResult == VK_INCOMPLETE ) {
                        report << "Partial diagnostics: one or more bounded output capacities were insufficient.\n";
                    }

                    const auto addressCount{ std::min<size_t>( counts.addressInfoCount, addresses.size() ) };
                    for ( size_t index{}; index < addressCount; ++index ) {
                        const auto &address{ addresses[index] };
                        report << "Address[" << index << "]: " << GetFaultAddressTypeName( address.addressType )
                               << " (" << address.addressType << "), address=0x" << std::hex << address.reportedAddress
                               << ", precision=0x" << address.addressPrecision << std::dec << '\n';
                    }

                    const auto vendorCount{ std::min<size_t>( counts.vendorInfoCount, vendors.size() ) };
                    for ( size_t index{}; index < vendorCount; ++index ) {
                        const auto &vendor{ vendors[index] };
                        report << "Vendor[" << index << "]: " << GetBoundedText( vendor.description, sizeof( vendor.description ) )
                               << ", code=0x" << std::hex << vendor.vendorFaultCode
                               << ", data=0x" << vendor.vendorFaultData << std::dec << '\n';
                    }

                    const auto binaryBytes{ std::min<size_t>( static_cast<size_t>( counts.vendorBinarySize ), binary.size() ) };
                    if ( binaryBytes != 0 ) {
                        const auto binaryPath{ directory / ( stem + ".bin" ) };
                        std::ofstream dump{ binaryPath, std::ios::out | std::ios::binary | std::ios::trunc };
                        dump.write( binary.data(), static_cast<std::streamsize>( binaryBytes ) );
                        dump.close();
                        report << "Vendor binary: " << GetPathText( binaryPath.filename() ) << '\n'
                               << "Vendor binary bytes: " << binaryBytes << '\n'
                               << "Vendor binary saved: " << ( dump ? "yes" : "no" ) << '\n';
                    }
                }
            }
        }

        report.close();
        if ( !report ) {
            throw std::runtime_error{ "Cannot finish Vulkan device-fault report" };
        }
        MKT_CORE_LOGGER_ERROR( "Vulkan device lost at {}. GPU crash report: {}", operation, GetPathText( path ) );
    }
}
