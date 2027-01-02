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

#include <ranges>

#include <EASTL/array.h>
#include <EASTL/vector.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/string_view.h>
#include <EASTL/unordered_set.h>

#include <volk.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Memory/Allocator.hh>

#include <Platform/Utility.hh>

#include <Rhi/Vulkan/VulkanContextProvider.hh>
#include <Rhi/Vulkan/VulkanDevice.hh>
#include <Rhi/Vulkan/VulkanDlss.hh>
#include <Rhi/Vulkan/VulkanHelpers.hh>

namespace mikoto::rhi::vulkan {

    using namespace mikoto::core;
    using namespace mikoto::platform;

    static auto SetupDebugMessengerCreateInfo( VkDebugUtilsMessengerCreateInfoEXT& createInfo ) -> void {
        MKT_BEGIN_PROFILER();

        createInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                     VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;

        createInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;

        createInfo.pfnUserCallback =
            []( VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
                VkDebugUtilsMessageTypeFlagsEXT messageType,
                const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
                void* pUserData ) -> VKAPI_ATTR VkBool32 {
            // Unused
            ( void )messageSeverity;
            ( void )messageType;
            ( void )pUserData;

            switch ( messageSeverity ) {
                case VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT:
                    MKT_CORE_LOGGER_ERROR( "Vulkan [Error] {}", pCallbackData->pMessage );
                    break;
                case VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT:
                    MKT_CORE_LOGGER_WARN( "Vulkan [Warn] {}", pCallbackData->pMessage );
                    break;
                case VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT:
                    MKT_CORE_LOGGER_INFO( "Vulkan [Info] {}", pCallbackData->pMessage );
                    break;
                case VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT:
                    MKT_CORE_LOGGER_DEBUG( "Vulkan [Debug] {}", pCallbackData->pMessage );
                    break;
                default:
                    MKT_CORE_LOGGER_ERROR( "Vulkan [Unhandled Severity] {}", pCallbackData->pMessage );
                    break;
            }

            return VK_FALSE;
        };
    }

    MKT_NODISCARD static auto CreateDebugUtilsMessengerEXT(
        VkInstance instance,
        VkDebugUtilsMessengerCreateInfoEXT* pCreateInfo,
        VkAllocationCallbacks* pAllocator,
        VkDebugUtilsMessengerEXT* pDebugMessenger ) -> VkResult {
        MKT_BEGIN_PROFILER();

        if ( vkCreateDebugUtilsMessengerEXT == nullptr ) {
            MKT_CORE_LOGGER_ERROR( "Could not create DebugUtilsMessengerEXT extension 'vkCreateDebugUtilsMessengerEXT' is not available." );
            return VK_ERROR_EXTENSION_NOT_PRESENT;
        }

        return vkCreateDebugUtilsMessengerEXT( instance, pCreateInfo, pAllocator, pDebugMessenger );
    }

    ContextProvider::ContextProvider( const rhi::ContextProviderCreateInfo& createInfo )
        : mCreateInfo{ createInfo } {
    }

    ContextProvider::~ContextProvider() {
        // Initialize can throw after the instance is made.
        Shutdown();
    }

    auto ContextProvider::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( volkInitialize() != VK_SUCCESS ) {
            MKT_THROW_RUNTIME_ERROR( "No Vulkan loader found." );
        }

        if ( mCreateInfo.mValidation != rhi::ValidationLevel::eOff && !IsValidationAvailable() ) {
            MKT_CORE_LOGGER_WARN( "Requested validation layers are not available!" );
            mCreateInfo.mValidation = rhi::ValidationLevel::eOff;
        }

        CreateInstance();
        QueryPhysicalDevices();
    }

    auto ContextProvider::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        mPhysicalDevices.clear();

        if ( mDebugMessenger != VK_NULL_HANDLE ) {
            vkDestroyDebugUtilsMessengerEXT( mInstance, mDebugMessenger, nullptr );
            mDebugMessenger = VK_NULL_HANDLE;
        }

        if ( mInstance != VK_NULL_HANDLE ) {
            vkDestroyInstance( mInstance, nullptr );
            mInstance = VK_NULL_HANDLE;
        }
    }

    auto ContextProvider::CreateDevice( const rhi::GpuDeviceCreateInfo& createInfo ) -> eastl::unique_ptr<rhi::IGpuDevice> {
        MKT_BEGIN_PROFILER();
        return eastl::make_unique<Device>( *this, createInfo );
    }

    auto ContextProvider::GetGraphicsApi() const -> rhi::GraphicsAPI {
        return mCreateInfo.mApi;
    }

    auto ContextProvider::GetValidationLevel() const -> rhi::ValidationLevel {
        return mCreateInfo.mValidation;
    }

    auto ContextProvider::GetCrashDiagnosticsLevel() const -> rhi::CrashDiagnosticsLevel {
        return mCreateInfo.mCrashDiagnostics;
    }

    auto ContextProvider::GetInstance() const -> VkInstance {
        return mInstance;
    }

    auto ContextProvider::GetApiVersion() const -> core::u32 {
        return kApiVersion;
    }

    auto ContextProvider::GetPhysicalDevices() const -> eastl::span<const PhysicalDevice> {
        return mPhysicalDevices;
    }

    auto ContextProvider::AreDlssExtensionsEnabled() const -> bool {
        return mDlssExtensionsEnabled;
    }

    auto ContextProvider::IsValidationAvailable() -> bool {
        MKT_BEGIN_PROFILER();

        core::u32 layerCount{};
        vkEnumerateInstanceLayerProperties( MKT_ADDRESSOF( layerCount ), nullptr );

        eastl::vector<VkLayerProperties> layers( layerCount );
        vkEnumerateInstanceLayerProperties( MKT_ADDRESSOF( layerCount ), layers.data() );

        const auto found{ std::ranges::find_if( layers, []( const VkLayerProperties& layer ) -> bool {
            return eastl::string_view{ kValidationLayer } == layer.layerName;
        } ) };

        if ( found == layers.end() ) {
            return false;
        }

        MKT_CORE_LOGGER_INFO( "Vulkan validation layer: {} (API {}.{}.{})", kValidationLayer,
            VK_VERSION_MAJOR( found->specVersion ), VK_VERSION_MINOR( found->specVersion ),
            VK_VERSION_PATCH( found->specVersion ) );

        return true;
    }

    auto ContextProvider::ChooseExtensions() -> eastl::unordered_set<eastl::string> {
        MKT_BEGIN_PROFILER();

        // A set, because several ask for the same ones.
        eastl::unordered_set<eastl::string> extensions{};
        extensions.emplace( VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME );
        extensions.emplace( VK_EXT_DEBUG_UTILS_EXTENSION_NAME );

        if ( mCreateInfo.mValidation == rhi::ValidationLevel::eGpuAssisted ) {
            extensions.emplace( VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME );
        }

        if ( mCreateInfo.mPresentsToWindows ) {
            const auto window{ platform::GetWindowVulkanExtensions() };
            extensions.insert( window.begin(), window.end() );
        }

        // Discover optional NGX instance extensions before vkCreateInstance.
        // Unsupported installations retain the ordinary Vulkan rendering path.
        core::u32 availableCount{};
        const auto dlss{ GetDlssInstanceExtensions() };
        MKT_VK_CHECK( vkEnumerateInstanceExtensionProperties( nullptr, MKT_ADDRESSOF( availableCount ), nullptr ) );

        eastl::vector<VkExtensionProperties> available( availableCount );
        MKT_VK_CHECK( vkEnumerateInstanceExtensionProperties( nullptr, MKT_ADDRESSOF( availableCount ), available.data() ) );

        mDlssExtensionsEnabled = dlss.mAvailable && std::ranges::all_of( dlss.mNames, [&]( const auto& name ) {
            return std::ranges::any_of( available, [&]( const auto& extension ) {
                return name == extension.extensionName;
            } );
        } );

        if ( mDlssExtensionsEnabled ) {
            for ( const auto& extension: dlss.mNames ) {
                extensions.emplace( extension.c_str() );
            }
        }

        return extensions;
    }

    auto ContextProvider::CreateInstance() -> void {
        MKT_BEGIN_PROFILER();
        const bool validates{ mCreateInfo.mValidation != rhi::ValidationLevel::eOff };
        const bool gpuAssisted{ mCreateInfo.mValidation == rhi::ValidationLevel::eGpuAssisted };

        // TODO: Test VK_LAYER_LUNARG_api_dump

        VkApplicationInfo appInfo{ initializers::ApplicationInfo() };
        appInfo.pApplicationName = kApplicationName;
        appInfo.pEngineName = kEngineName;
        appInfo.applicationVersion = kApplicationVersion;
        appInfo.engineVersion = kEngineVersion;
        appInfo.apiVersion = kApiVersion;

        const auto extensions{ ChooseExtensions() };
        eastl::vector<core::cstr> extensionNames{};
        extensionNames.reserve( extensions.size() );

        for ( const auto& extension: extensions ) {
            extensionNames.emplace_back( extension.c_str() );
        }

        VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo{ initializers::DebugUtilsMessengerCreateInfoEXT() };
        SetupDebugMessengerCreateInfo( debugCreateInfo );

        // Prepare structures for Core/GPU assisted validation layers
        // https://docs.vulkan.org/samples/latest/samples/extensions/layer_settings/README.html#_vk_ext_layer_settings_configure_validation_layers_programmatically
        eastl::array<VkValidationFeatureEnableEXT, 4> enabledFeatures{
            VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT,
            VK_VALIDATION_FEATURE_ENABLE_BEST_PRACTICES_EXT,
            VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_RESERVE_BINDING_SLOT_EXT,
            VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT
        };

        VkValidationFeaturesEXT validationFeatures{
            .sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT,
            .pNext = MKT_ADDRESSOF( debugCreateInfo ),
            .enabledValidationFeatureCount = core::as<core::u32>( enabledFeatures.size() ),
            .pEnabledValidationFeatures = enabledFeatures.data(),
            .disabledValidationFeatureCount = 0,
            .pDisabledValidationFeatures = nullptr
        };

        VkInstanceCreateInfo createInfo{ initializers::InstanceCreateInfo() };
        createInfo.pNext = nullptr;
        createInfo.pApplicationInfo = MKT_ADDRESSOF( appInfo );
        createInfo.enabledExtensionCount = core::as<core::u32>( extensionNames.size() );
        createInfo.ppEnabledExtensionNames = extensionNames.data();

        if ( validates ) {
            // GPU instrumentation supplements core validation. Keep startup diagnostics in the chain.
            createInfo.pNext = MKT_ADDRESSOF( debugCreateInfo );

            if ( gpuAssisted ) {
                createInfo.pNext = MKT_ADDRESSOF( validationFeatures );
            }

            createInfo.enabledLayerCount = 1;
            createInfo.ppEnabledLayerNames = MKT_ADDRESSOF( kValidationLayer );
        }

        MKT_VK_CHECK( vkCreateInstance( MKT_ADDRESSOF( createInfo ), nullptr, MKT_ADDRESSOF( mInstance ) ) );

        // Load extensions
        volkLoadInstance( mInstance );

        if ( validates ) {
            MKT_CORE_LOGGER_INFO( "Vulkan validation: {}.", gpuAssisted ? "GPU-assisted" : "core" );
            MKT_VK_CHECK( CreateDebugUtilsMessengerEXT( mInstance, MKT_ADDRESSOF( debugCreateInfo ), nullptr, MKT_ADDRESSOF( mDebugMessenger ) ) );
        }
    }

    auto PhysicalDevice::GetFamilyIndexWithSupport( rhi::QueueOpSupportFlags ops ) const -> core::i32 {
        MKT_BEGIN_PROFILER();
        const auto it{ std::ranges::find_if( mQueueInfos, [ops]( const std::pair<const core::u32, VulkanQueueData>& data ) {
            return data.second.mOpSupportFlags.Has( ops );
        } ) };

        if ( it != mQueueInfos.end() ) {
            return it->second.FamilyIndex;
        }

        return kInvalidQueueFamilyIndex;
    }

    auto PhysicalDevice::GetQueueWithSupport( rhi::QueueOpSupportFlags ops ) const -> const VulkanQueueData* {
        MKT_BEGIN_PROFILER();
        const auto it{ std::ranges::find_if( mQueueInfos, [ops]( const std::pair<const core::u32, VulkanQueueData>& data ) {
            return data.second.mOpSupportFlags.Has( ops );
        } ) };

        if ( it != mQueueInfos.end() ) {
            return MKT_ADDRESSOF( it->second );
        }

        return nullptr;
    }

    auto PhysicalDevice::GetDedicatedQueueWithSupport( rhi::QueueOpSupportFlags ops, rhi::QueueOpSupportFlags excluded ) const -> const VulkanQueueData* {
        MKT_BEGIN_PROFILER();
        const auto it{ std::ranges::find_if( mQueueInfos, [ops, excluded]( const std::pair<const core::u32, VulkanQueueData>& data ) {
            return data.second.mOpSupportFlags.Has( ops ) && !( data.second.mOpSupportFlags & excluded );
        } ) };

        if ( it != mQueueInfos.end() ) {
            return MKT_ADDRESSOF( it->second );
        }

        return GetQueueWithSupport( ops );
    }

    auto PhysicalDevice::HasQueueSupport( rhi::QueueOpSupportFlags ops ) const -> bool {
        MKT_BEGIN_PROFILER();
        // Different queue families may supply different roles, but every requested role is required.
        QueueOpSupportFlags supported{};

        for ( const auto& [familyIndex, queue]: mQueueInfos ) {
            supported |= queue.mOpSupportFlags;
        }

        return ( supported & ops ) == ops;
    }

    auto PhysicalDevice::IsExtensionAvailable( eastl::string_view name ) const -> bool {
        MKT_BEGIN_PROFILER();
        return mAvailableExtensions.contains( eastl::string{ name } );
    }

    auto PhysicalDevice::GetSupportedFeatures() const -> GpuFeatureSupportFlags {
        MKT_BEGIN_PROFILER();
        GpuFeatureSupportFlags supported{ GpuFeatureSupportFlagsBits::None };

        // Core optional features do not depend on what a logical device requests.
        if ( mFeatures.samplerAnisotropy ) {
            supported |= GpuFeatureSupportFlagsBits::AnisotropicFiltering;
        }

        if ( mFeatures.fillModeNonSolid ) {
            supported |= GpuFeatureSupportFlagsBits::HardwareWireframe;
        }

        if ( mFeatures.textureCompressionBC ) {
            supported |= GpuFeatureSupportFlagsBits::BCTextureCompression;
        }

        // These are the descriptor-indexing features used by Mikoto's bindless tables.
        if ( mFeatures12.descriptorIndexing && mFeatures12.runtimeDescriptorArray &&
             mFeatures12.shaderSampledImageArrayNonUniformIndexing &&
             mFeatures12.descriptorBindingUniformBufferUpdateAfterBind &&
             mFeatures12.descriptorBindingSampledImageUpdateAfterBind &&
             mFeatures12.descriptorBindingStorageBufferUpdateAfterBind &&
             mFeatures12.descriptorBindingStorageImageUpdateAfterBind &&
             mFeatures12.descriptorBindingUpdateUnusedWhilePending &&
             mFeatures12.descriptorBindingPartiallyBound && mFeatures12.descriptorBindingVariableDescriptorCount ) {
            supported |= GpuFeatureSupportFlagsBits::BindlessDescriptorTables;
        }

        // Both traversal APIs share acceleration structures and Mikoto's bindless TLAS
        // descriptors. Query support independently: ray queries do not require pipelines.
        // https://docs.vulkan.org/guide/latest/extensions/ray_tracing.html
        const bool accelerationStructures{
            IsExtensionAvailable( VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME ) &&
            IsExtensionAvailable( VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME ) &&
            mFeatures12.bufferDeviceAddress && mAccelerationFeatures.accelerationStructure &&
            mAccelerationFeatures.descriptorBindingAccelerationStructureUpdateAfterBind
        };
        if ( accelerationStructures && IsExtensionAvailable( VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME ) &&
             mRayTracingFeatures.rayTracingPipeline ) {
            supported |= GpuFeatureSupportFlagsBits::RayTracingPipelines;
        }

        if ( accelerationStructures && IsExtensionAvailable( VK_KHR_RAY_QUERY_EXTENSION_NAME ) &&
             mRayQueryFeatures.rayQuery ) {
            supported |= GpuFeatureSupportFlagsBits::RayQueries;
        }

        // The commands are core in Vulkan 1.2, but their feature bit remains optional.
        // Logical-device creation separately honors the configured feature request.
        if ( mFeatures12.drawIndirectCount ) {
            supported |= GpuFeatureSupportFlagsBits::DrawIndirectCount;
        }

        // Reordering only regroups ray-generation threads, so it needs the pipeline feature too.
        if ( ( supported & GpuFeatureSupportFlagsBits::RayTracingPipelines ) != 0 &&
             IsExtensionAvailable( VK_EXT_RAY_TRACING_INVOCATION_REORDER_EXTENSION_NAME ) && mReorderFeatures.rayTracingInvocationReorder ) {
            supported |= GpuFeatureSupportFlagsBits::ShaderExecutionReordering;
        }

        // Micromaps attach to bottom-level structures, which either traversal feature builds.
        if ( accelerationStructures && IsExtensionAvailable( VK_EXT_OPACITY_MICROMAP_EXTENSION_NAME ) && mMicromapFeatures.micromap ) {
            supported |= GpuFeatureSupportFlagsBits::OpacityMicromaps;
        }

        if ( accelerationStructures && IsExtensionAvailable( VK_NV_CLUSTER_ACCELERATION_STRUCTURE_EXTENSION_NAME ) && mClusterFeatures.clusterAccelerationStructure ) {
            supported |= GpuFeatureSupportFlagsBits::ClusterStructures;
        }

        if ( accelerationStructures && IsExtensionAvailable( VK_NV_PARTITIONED_ACCELERATION_STRUCTURE_EXTENSION_NAME ) && mPartitionFeatures.partitionedAccelerationStructure ) {
            supported |= GpuFeatureSupportFlagsBits::PartitionedTopLevels;
        }

        // Pipelines say that they trace tubes with a flag that needs the second extension.
        if ( accelerationStructures && IsExtensionAvailable( VK_NV_RAY_TRACING_LINEAR_SWEPT_SPHERES_EXTENSION_NAME ) && mTubeFeatures.linearSweptSpheres &&
             IsExtensionAvailable( VK_KHR_MAINTENANCE_5_EXTENSION_NAME ) && mMaintenance5Features.maintenance5 ) {
            supported |= GpuFeatureSupportFlagsBits::RayTracingTubes;
        }

        if ( IsExtensionAvailable( VK_EXT_MESH_SHADER_EXTENSION_NAME ) && mMeshFeatures.meshShader ) {
            supported |= GpuFeatureSupportFlagsBits::MeshShaders;
            if ( mMeshFeatures.taskShader ) {
                supported |= GpuFeatureSupportFlagsBits::TaskShaders;
            }

            if ( mMeshFeatures.meshShaderQueries ) {
                supported |= GpuFeatureSupportFlagsBits::MeshShaderQueries;
            }
        }

        if ( mFeatures12.shaderBufferInt64Atomics ) {
            supported |= GpuFeatureSupportFlagsBits::BufferInt64Atomics;
        }

        if ( IsExtensionAvailable( VK_EXT_DEVICE_FAULT_EXTENSION_NAME ) && mFaultFeatures.deviceFault ) {
            supported |= GpuFeatureSupportFlagsBits::DeviceFaultReporting;
        }

        // The window system says which families can present. Each swap chain checks its own surface.
        if ( IsExtensionAvailable( VK_KHR_SWAPCHAIN_EXTENSION_NAME ) && HasQueueSupport( QueueOpSupportFlagsBits::Presentation ) ) {
            supported |= GpuFeatureSupportFlagsBits::WindowPresentation;
        }

        if (IsExtensionAvailable( VK_KHR_VIDEO_QUEUE_EXTENSION_NAME ) &&
            IsExtensionAvailable( VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME ) ) {
            supported |= GpuFeatureSupportFlagsBits::VideoDecoding;
        }

        if (IsExtensionAvailable( VK_KHR_VIDEO_QUEUE_EXTENSION_NAME ) &&
            IsExtensionAvailable( VK_KHR_VIDEO_ENCODE_QUEUE_EXTENSION_NAME ) &&
            IsExtensionAvailable( VK_KHR_VIDEO_ENCODE_H264_EXTENSION_NAME ) &&
            HasQueueSupport( QueueOpSupportFlagsBits::VideoEncode ) ) {
            supported |= GpuFeatureSupportFlagsBits::VideoEncoding;
        }

        return supported;
    }

    auto PhysicalDevice::IsExtensionListAvailable( eastl::span<eastl::string> extensions ) const -> bool {
        MKT_BEGIN_PROFILER();
        return std::ranges::all_of( extensions.begin(), extensions.end(),
            [this]( auto const& name ) {
            return IsExtensionAvailable( name );
        } );
    }

    auto ContextProvider::QueryPhysicalDevices() -> void {
        MKT_BEGIN_PROFILER();

        core::u32 deviceCount{};
        vkEnumeratePhysicalDevices( mInstance, MKT_ADDRESSOF( deviceCount ), nullptr );

        eastl::vector<VkPhysicalDevice> devices( deviceCount );
        vkEnumeratePhysicalDevices( mInstance, MKT_ADDRESSOF( deviceCount ), devices.data() );

        mPhysicalDevices.reserve( deviceCount );

        for ( VkPhysicalDevice& vkPhysicalDevice: devices ) {
            auto& physicalDevice{ mPhysicalDevices.emplace_back() };

            // Physical device
            physicalDevice.mPhysicalDevice = vkPhysicalDevice;

            // Extensions
            core::u32 extensionCount{};
            vkEnumerateDeviceExtensionProperties( vkPhysicalDevice, nullptr, MKT_ADDRESSOF( extensionCount ), nullptr );
            eastl::vector<VkExtensionProperties> extensions( extensionCount );

            vkEnumerateDeviceExtensionProperties( vkPhysicalDevice, nullptr, MKT_ADDRESSOF( extensionCount ), extensions.data() );
            std::ranges::for_each( extensions, [&]( const VkExtensionProperties& extension ) mutable {
                physicalDevice.mAvailableExtensions.emplace( extension.extensionName );
            } );

            // Query core and extension features once, alongside the cached extension list.
            // Querying support does not enable anything on a logical device.
            physicalDevice.mFeatures2.pNext = MKT_ADDRESSOF( physicalDevice.mFeatures11 );
            physicalDevice.mFeatures11.pNext = MKT_ADDRESSOF( physicalDevice.mFeatures12 );
            physicalDevice.mFeatures12.pNext = MKT_ADDRESSOF( physicalDevice.mFeatures13 );

            if ( physicalDevice.IsExtensionAvailable( VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME ) ) {
                physicalDevice.mAccelerationFeatures.pNext = physicalDevice.mFeatures13.pNext;
                physicalDevice.mFeatures13.pNext = MKT_ADDRESSOF( physicalDevice.mAccelerationFeatures );
            }

            if ( physicalDevice.IsExtensionAvailable( VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME ) ) {
                physicalDevice.mRayTracingFeatures.pNext = physicalDevice.mFeatures13.pNext;
                physicalDevice.mFeatures13.pNext = MKT_ADDRESSOF( physicalDevice.mRayTracingFeatures );
            }

            if ( physicalDevice.IsExtensionAvailable( VK_KHR_RAY_QUERY_EXTENSION_NAME ) ) {
                physicalDevice.mRayQueryFeatures.pNext = physicalDevice.mFeatures13.pNext;
                physicalDevice.mFeatures13.pNext = MKT_ADDRESSOF( physicalDevice.mRayQueryFeatures );
            }

            if ( physicalDevice.IsExtensionAvailable( VK_EXT_MESH_SHADER_EXTENSION_NAME ) ) {
                physicalDevice.mMeshFeatures.pNext = physicalDevice.mFeatures13.pNext;
                physicalDevice.mFeatures13.pNext = MKT_ADDRESSOF( physicalDevice.mMeshFeatures );
            }

            if ( physicalDevice.IsExtensionAvailable( VK_EXT_DEVICE_FAULT_EXTENSION_NAME ) ) {
                physicalDevice.mFaultFeatures.pNext = physicalDevice.mFeatures13.pNext;
                physicalDevice.mFeatures13.pNext = &physicalDevice.mFaultFeatures;
            }

            if ( physicalDevice.IsExtensionAvailable( VK_EXT_RAY_TRACING_INVOCATION_REORDER_EXTENSION_NAME ) ) {
                physicalDevice.mReorderFeatures.pNext = physicalDevice.mFeatures13.pNext;
                physicalDevice.mFeatures13.pNext = &physicalDevice.mReorderFeatures;
            }

            if ( physicalDevice.IsExtensionAvailable( VK_EXT_OPACITY_MICROMAP_EXTENSION_NAME ) ) {
                physicalDevice.mMicromapFeatures.pNext = physicalDevice.mFeatures13.pNext;
                physicalDevice.mFeatures13.pNext = &physicalDevice.mMicromapFeatures;
            }

            if ( physicalDevice.IsExtensionAvailable( VK_NV_CLUSTER_ACCELERATION_STRUCTURE_EXTENSION_NAME ) ) {
                physicalDevice.mClusterFeatures.pNext = physicalDevice.mFeatures13.pNext;
                physicalDevice.mFeatures13.pNext = &physicalDevice.mClusterFeatures;
            }

            if ( physicalDevice.IsExtensionAvailable( VK_NV_PARTITIONED_ACCELERATION_STRUCTURE_EXTENSION_NAME ) ) {
                physicalDevice.mPartitionFeatures.pNext = physicalDevice.mFeatures13.pNext;
                physicalDevice.mFeatures13.pNext = &physicalDevice.mPartitionFeatures;
            }

            if ( physicalDevice.IsExtensionAvailable( VK_NV_RAY_TRACING_LINEAR_SWEPT_SPHERES_EXTENSION_NAME ) ) {
                physicalDevice.mTubeFeatures.pNext = physicalDevice.mFeatures13.pNext;
                physicalDevice.mFeatures13.pNext = &physicalDevice.mTubeFeatures;
            }

            if ( physicalDevice.IsExtensionAvailable( VK_KHR_MAINTENANCE_5_EXTENSION_NAME ) ) {
                physicalDevice.mMaintenance5Features.pNext = physicalDevice.mFeatures13.pNext;
                physicalDevice.mFeatures13.pNext = &physicalDevice.mMaintenance5Features;
            }

            vkGetPhysicalDeviceFeatures2( vkPhysicalDevice, MKT_ADDRESSOF( physicalDevice.mFeatures2 ) );
            physicalDevice.mFeatures = physicalDevice.mFeatures2.features;

            // Do not retain self-referencing pointers when PhysicalDevice is copied or moved.
            physicalDevice.mFeatures2.pNext = nullptr;
            physicalDevice.mFeatures11.pNext = nullptr;
            physicalDevice.mFeatures12.pNext = nullptr;
            physicalDevice.mFeatures13.pNext = nullptr;
            physicalDevice.mAccelerationFeatures.pNext = nullptr;
            physicalDevice.mRayTracingFeatures.pNext = nullptr;
            physicalDevice.mRayQueryFeatures.pNext = nullptr;
            physicalDevice.mMeshFeatures.pNext = nullptr;
            physicalDevice.mFaultFeatures.pNext = nullptr;
            physicalDevice.mReorderFeatures.pNext = nullptr;
            physicalDevice.mMicromapFeatures.pNext = nullptr;
            physicalDevice.mClusterFeatures.pNext = nullptr;
            physicalDevice.mPartitionFeatures.pNext = nullptr;
            physicalDevice.mTubeFeatures.pNext = nullptr;
            physicalDevice.mMaintenance5Features.pNext = nullptr;

            // Adapter identity, limits and memory heaps are also independent of requests.
            vkGetPhysicalDeviceProperties( vkPhysicalDevice, MKT_ADDRESSOF( physicalDevice.mProperties ) );
            vkGetPhysicalDeviceMemoryProperties( vkPhysicalDevice, MKT_ADDRESSOF( physicalDevice.mMemoryProperties ) );

            // Cache the exact format/usage combinations once per adapter. General
            // framebuffer sample-count limits do not guarantee HDR sampling/copy support.
            // An unsupported combination retains a zero sample mask, rather than
            // failing device enumeration or being queried again for every sample count.
            if ( vkGetPhysicalDeviceImageFormatProperties( vkPhysicalDevice, VK_FORMAT_R16G16B16A16_SFLOAT,
                     VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     0, MKT_ADDRESSOF( physicalDevice.mSceneColorImageProperties ) ) != VK_SUCCESS ) {
                physicalDevice.mSceneColorImageProperties = {};
            }

            if ( vkGetPhysicalDeviceImageFormatProperties( vkPhysicalDevice, VK_FORMAT_D32_SFLOAT,
                     VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                     0, MKT_ADDRESSOF( physicalDevice.mSceneDepthImageProperties ) ) != VK_SUCCESS ) {
                physicalDevice.mSceneDepthImageProperties = {};
            }

            // Queues info
            core::u32 queueFamilyCount{};
            vkGetPhysicalDeviceQueueFamilyProperties( vkPhysicalDevice, MKT_ADDRESSOF( queueFamilyCount ), nullptr );

            eastl::vector<VkQueueFamilyProperties> queueFamilies( queueFamilyCount );
            vkGetPhysicalDeviceQueueFamilyProperties( vkPhysicalDevice, std::addressof( queueFamilyCount ), queueFamilies.data() );

            eastl::vector<VkQueueFamilyVideoPropertiesKHR> videoFamilies( queueFamilyCount,
                initializers::QueueFamilyVideoPropertiesKHR() );
            eastl::vector<VkQueueFamilyProperties2> queueDetails( queueFamilyCount,
                initializers::QueueFamilyProperties2() );

            if ( physicalDevice.IsExtensionAvailable( VK_KHR_VIDEO_QUEUE_EXTENSION_NAME ) ) {
                for ( core::u32 index{}; index < queueFamilyCount; ++index ) {
                    queueDetails[index].pNext = &videoFamilies[index];
                }

                vkGetPhysicalDeviceQueueFamilyProperties2( vkPhysicalDevice, &queueFamilyCount, queueDetails.data() );
            }

            // Vulkan does not give the family index,
            // so I need to manually keep track of it
            // Each family can have multiple queues
            for ( core::u32 queueFamilyIndex{}; queueFamilyIndex < core::as<core::u32>( queueFamilies.size() ); queueFamilyIndex++ ) {
                VkQueueFamilyProperties& properties{ queueFamilies[queueFamilyIndex] };

                if ( properties.queueCount == 0 ) {
                    continue;
                }

                VulkanQueueData& queueData{ physicalDevice.mQueueInfos[queueFamilyIndex] };

                // Fill info
                queueData.FamilyIndex = queueFamilyIndex;
                queueData.mProperties = properties;

                if ( ( properties.queueFlags & VK_QUEUE_VIDEO_DECODE_BIT_KHR ) &&
                     ( videoFamilies[queueFamilyIndex].videoCodecOperations & VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR ) ) {
                    queueData.mOpSupportFlags |= rhi::QueueOpSupportFlagsBits::VideoDecode;
                }

                if ( ( properties.queueFlags & VK_QUEUE_VIDEO_ENCODE_BIT_KHR ) &&
                     ( videoFamilies[queueFamilyIndex].videoCodecOperations & VK_VIDEO_CODEC_OPERATION_ENCODE_H264_BIT_KHR ) ) {
                    queueData.mOpSupportFlags |= rhi::QueueOpSupportFlagsBits::VideoEncode;
                }

                // Check if the queue supports graphics operations
                if ( properties.queueFlags & VK_QUEUE_GRAPHICS_BIT ) {
                    queueData.mOpSupportFlags |= rhi::QueueOpSupportFlagsBits::Graphics;
                }

                // Check if the queue supports transfer operations
                if ( properties.queueFlags & VK_QUEUE_TRANSFER_BIT ) {
                    queueData.mOpSupportFlags |= rhi::QueueOpSupportFlagsBits::Transfer;
                }

                // Check if the queue supports compute operations
                if ( properties.queueFlags & VK_QUEUE_COMPUTE_BIT ) {
                    queueData.mOpSupportFlags |= rhi::QueueOpSupportFlagsBits::Compute;
                }

                if ( mCreateInfo.mPresentsToWindows && platform::SupportsVulkanPresentation( mInstance, vkPhysicalDevice, queueFamilyIndex ) ) {
                    queueData.mOpSupportFlags |= rhi::QueueOpSupportFlagsBits::Presentation;
                }
            }
        }
    }
}// namespace mikoto::rhi::vulkan
