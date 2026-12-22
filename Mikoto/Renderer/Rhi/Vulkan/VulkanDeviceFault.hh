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

#ifndef MIKOTO_RENDERER_RHI_VULKAN_VULKAN_DEVICE_FAULT_HH
#define MIKOTO_RENDERER_RHI_VULKAN_VULKAN_DEVICE_FAULT_HH

#include <atomic>
#include <filesystem>
#include <mutex>
#include <source_location>

#include <volk.h>

#include <Core/Core.hh>

namespace mikoto::renderer::vulkan {
    // A device-owned, best-effort crash reporter. It never submits GPU work or
    // waits for recovery; the caller retains the original VkResult/error policy.
    class DeviceFaultReporter final {
    public:
        auto Initialize( VkDevice device, const VkPhysicalDeviceProperties &properties,
            PFN_vkGetDeviceFaultInfoEXT query, bool vendorBinaryEnabled,
            const std::filesystem::path &directory ) -> void;

        auto Report( VkResult result, const char *operation,
            const std::source_location &location = std::source_location::current() ) noexcept -> void;

        // Device destruction joins an in-progress report from another queue's
        // error path before invalidating the native handle used by the query.
        auto WaitForReport() -> void;

        MKT_NODISCARD auto IsDeviceLost() const noexcept -> bool;

        MKT_NODISCARD static auto GetReportDirectory() -> std::filesystem::path;

    private:
        // [Internal usage]
        auto WriteReport( const char *operation, const std::source_location &location ) -> void;

    private:
        VkDevice mDevice{};
        VkPhysicalDeviceProperties mProperties{};

        PFN_vkGetDeviceFaultInfoEXT mQuery{};

        std::mutex mReportMutex{};
        std::atomic_bool mDeviceLost{};
        std::filesystem::path mDirectory{};

        bool mVendorBinaryEnabled{};
    };
}

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_DEVICE_FAULT_HH
