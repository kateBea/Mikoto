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

#ifndef MIKOTO_RHI_VULKAN_VULKAN_CONTEXT_PROVIDER_HH
#define MIKOTO_RHI_VULKAN_VULKAN_CONTEXT_PROVIDER_HH

#include <EASTL/span.h>
#include <EASTL/memory.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/unordered_set.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <volk.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Rhi/ContextProvider.hh>
#include <Rhi/GpuDevice.hh>
#include <Rhi/Types.hh>

namespace mikoto::rhi::vulkan {

    struct VulkanQueueData {
        core::u32 FamilyIndex{};
        rhi::QueueOpSupportFlags mOpSupportFlags{};
        VkQueueFamilyProperties mProperties{};
    };

    struct PhysicalDevice {
        static constexpr core::i32 kInvalidQueueFamilyIndex{ -1 };

        VkPhysicalDevice mPhysicalDevice{};


        // Properties
        VkPhysicalDeviceFeatures mFeatures{};
        VkPhysicalDeviceProperties mProperties{};
        VkPhysicalDeviceMemoryProperties mMemoryProperties{};

        // Optimal 2D format limits for the scene HDR color and depth usages.
        VkImageFormatProperties mSceneColorImageProperties{};
        VkImageFormatProperties mSceneDepthImageProperties{};
        VkPhysicalDeviceFeatures2 mFeatures2{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };

        // Cached support, queried independently of logical-device requests.
        VkPhysicalDeviceVulkan11Features mFeatures11{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES };
        VkPhysicalDeviceVulkan12Features mFeatures12{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
        VkPhysicalDeviceVulkan13Features mFeatures13{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };

        // Ray tracing.
        VkPhysicalDeviceAccelerationStructureFeaturesKHR mAccelerationFeatures{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR };
        VkPhysicalDeviceRayTracingPipelineFeaturesKHR mRayTracingFeatures{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR };
        VkPhysicalDeviceRayQueryFeaturesKHR mRayQueryFeatures{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR };

        VkPhysicalDeviceMeshShaderFeaturesEXT mMeshFeatures{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT };

        VkPhysicalDeviceFaultFeaturesEXT mFaultFeatures{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT };
        VkPhysicalDeviceRayTracingInvocationReorderFeaturesEXT mReorderFeatures{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_INVOCATION_REORDER_FEATURES_EXT };
        VkPhysicalDeviceOpacityMicromapFeaturesEXT mMicromapFeatures{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPACITY_MICROMAP_FEATURES_EXT };
        VkPhysicalDeviceClusterAccelerationStructureFeaturesNV mClusterFeatures{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CLUSTER_ACCELERATION_STRUCTURE_FEATURES_NV };
        VkPhysicalDevicePartitionedAccelerationStructureFeaturesNV mPartitionFeatures{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PARTITIONED_ACCELERATION_STRUCTURE_FEATURES_NV };
        VkPhysicalDeviceRayTracingLinearSweptSpheresFeaturesNV mTubeFeatures{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_LINEAR_SWEPT_SPHERES_FEATURES_NV };
        VkPhysicalDeviceMaintenance5FeaturesKHR mMaintenance5Features{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR };

        ankerl::unordered_dense::set<eastl::string> mAvailableExtensions{};
        ankerl::unordered_dense::map<core::u32, VulkanQueueData> mQueueInfos{};
        
        MKT_NODISCARD auto IsExtensionAvailable( eastl::string_view name ) const -> bool;
        MKT_NODISCARD auto IsExtensionListAvailable( eastl::span<eastl::string> extensions ) const -> bool;

        MKT_NODISCARD auto GetSupportedFeatures() const -> rhi::GpuFeatureSupportFlags;
        MKT_NODISCARD auto GetFamilyIndexWithSupport( rhi::QueueOpSupportFlags ops ) const -> core::i32;

        MKT_NODISCARD auto HasQueueSupport( rhi::QueueOpSupportFlags ops ) const -> bool;
        MKT_NODISCARD auto GetQueueWithSupport( rhi::QueueOpSupportFlags ops ) const -> const VulkanQueueData*;

        // Prefers a family supporting @p ops without @p excluded (e.g. async compute
        // without graphics); falls back to GetQueueWithSupport( ops ).
        MKT_NODISCARD auto GetDedicatedQueueWithSupport( rhi::QueueOpSupportFlags ops, rhi::QueueOpSupportFlags excluded ) const -> const VulkanQueueData*;
    };

    // The one Vulkan instance, and the GPU Devices it found.
    class ContextProvider final : public rhi::IContextProvider, public core::INonCopyable, public core::INonMoveable {
    public:
        explicit ContextProvider( const rhi::ContextProviderCreateInfo& createInfo );

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        MKT_NODISCARD auto CreateDevice( const rhi::GpuDeviceCreateInfo& createInfo ) -> eastl::unique_ptr<rhi::IGpuDevice> override;

        MKT_NODISCARD auto GetGraphicsApi() const -> rhi::GraphicsAPI override;
        MKT_NODISCARD auto GetValidationLevel() const -> rhi::ValidationLevel override;
        MKT_NODISCARD auto GetCrashDiagnosticsLevel() const -> rhi::CrashDiagnosticsLevel override;

        MKT_NODISCARD auto GetInstance() const -> VkInstance;

        // The version the instance was made for, not what a GPU Device supports.
        MKT_NODISCARD auto GetApiVersion() const -> core::u32;

        // Stays the same until Shutdown, so devices may point into it.
        MKT_NODISCARD auto GetPhysicalDevices() const -> eastl::span<const PhysicalDevice>;

        // The instance has what DLSS asks for. Its device needs extensions of its own.
        MKT_NODISCARD auto AreDlssExtensionsEnabled() const -> bool;

        ~ContextProvider() override;

    private:
        // [Internal constants]
        static constexpr core::u32 kApiVersion{ VK_API_VERSION_1_3 };
        static constexpr core::u32 kApplicationVersion{ VK_MAKE_API_VERSION( 0, 1, 0, 0 ) };
        static constexpr core::u32 kEngineVersion{ VK_MAKE_API_VERSION( 0, 1, 0, 0 ) };

        static constexpr core::cstr kApplicationName{ "Mikoto Application" };
        static constexpr core::cstr kEngineName{ "Mikoto Vulkan Engine" };
        static constexpr core::cstr kValidationLayer{ "VK_LAYER_KHRONOS_validation" };

    private:
        // [Internal usage]
        auto CreateInstance() -> void;
        auto QueryPhysicalDevices() -> void;

        // What the window system, the validation and DLSS need.
        MKT_NODISCARD auto ChooseExtensions() -> eastl::unordered_set<eastl::string>;
        MKT_NODISCARD static auto IsValidationAvailable() -> bool;

    private:
        rhi::ContextProviderCreateInfo mCreateInfo{};

        VkInstance mInstance{};
        VkDebugUtilsMessengerEXT mDebugMessenger{};
        bool mDlssExtensionsEnabled{};

        eastl::vector<PhysicalDevice> mPhysicalDevices{};
    };

}// namespace mikoto

#endif// MIKOTO_RHI_VULKAN_VULKAN_CONTEXT_PROVIDER_HH

