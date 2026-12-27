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

#ifndef MIKOTO_RENDERER_RHI_VULKAN_VULKAN_DLSS_HH
#define MIKOTO_RENDERER_RHI_VULKAN_VULKAN_DLSS_HH

#include <string>
#include <vector>

#include <volk.h>

#include <Core/Core.hh>

#include <Renderer/Rhi/Denoiser.hh>
#include <Renderer/Rhi/Dlss.hh>

namespace mikoto::renderer::vulkan {

    /** What DLSS needs of Vulkan; asked before the instance and the device exist. */
    struct DlssExtensions {
        bool mAvailable{};
        std::vector<std::string> mNames{};
    };

    MKT_NODISCARD auto GetDlssInstanceExtensions() -> DlssExtensions;
    MKT_NODISCARD auto GetDlssDeviceExtensions( VkInstance instance, VkPhysicalDevice physical ) -> DlssExtensions;

    /** Starts the context, or says why there is none. */
    auto StartDlss( rhi::DlssContext &context, VkInstance instance, VkPhysicalDevice physical, VkDevice device, bool hasExtensions ) -> void;

    /** Records the making of a feature into @p commands. */
    MKT_NODISCARD auto CreateDlssFeature( rhi::DlssFeature &feature, rhi::DlssContext &context, VkDevice device, VkCommandBuffer commands,
        const rhi::DlssFeatureDescription &description ) -> bool;

    MKT_NODISCARD auto EvaluateDlss( rhi::DlssFeature &feature, VkCommandBuffer commands, const rhi::DenoiserDispatch &dispatch ) -> rhi::DlssResult;
}

#endif// MIKOTO_RENDERER_RHI_VULKAN_VULKAN_DLSS_HH
