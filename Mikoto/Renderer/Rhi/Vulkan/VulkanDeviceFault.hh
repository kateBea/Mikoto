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

#include <EASTL/string_view.h>

#include <volk.h>

#include <Core/Core.hh>

#include <Renderer/Rhi/CrashLog.hh>

namespace mikoto::renderer::vulkan {

    /** Adds what VK_EXT_device_fault knows; the driver's own dump becomes "<stem>.bin". */
    auto CollectDeviceFault( VkDevice device, bool vendorBinary, eastl::string_view stem, rhi::CrashLog::ReportInfo& info ) -> void;

    /** The furthest labels @p queue reached, from VK_NV_device_diagnostic_checkpoints. */
    MKT_NODISCARD auto GetQueueProgress( VkQueue queue, rhi::QueueType type ) -> rhi::CrashLog::QueueProgress;
}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_DEVICE_FAULT_HH
