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
#include <array>
#include <mutex>

#include <Renderer/Rhi/DlssSdk.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Vulkan/VulkanDlss.hh>
#include <Renderer/Rhi/Vulkan/VulkanHelpers.hh>

#if MIKOTO_ENABLE_DLSS
#include <nvsdk_ngx_vk.h>
#include <nvsdk_ngx_helpers_vk.h>
#include <nvsdk_ngx_helpers_dlssd_vk.h>
#endif

namespace mikoto::renderer::vulkan {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

#if MIKOTO_ENABLE_DLSS
    static constexpr std::array kDlssKinds{ DlssKind::eRayReconstruction, DlssKind::eAntiAliasing };

    static auto IsNvidia( const VkPhysicalDevice physical ) -> bool {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties( physical, &properties );
        return properties.vendorID == kNvidiaVendorId;
    }

    /** What any of the features needs; one that can't tell is left out. */
    template<typename Query>
    static auto CollectExtensions( const Query &query ) -> DlssExtensions {
        const std::lock_guard lock{ GetDlssMutex() };
        DlssExtensions extensions{};

        for ( const auto kind: kDlssKinds ) {
            const NVSDK_NGX_FeatureCommonInfo common{};
            const auto info{ GetDlssDiscoveryInfo( kind, common ) };
            u32 count{};
            VkExtensionProperties *properties{};

            if ( NVSDK_NGX_FAILED( query( info, count, properties ) ) ) {
                continue;
            }

            extensions.mAvailable = true;

            for ( u32 index{}; index < count; ++index ) {
                const std::string name{ properties[index].extensionName };

                if ( std::ranges::find( extensions.mNames, name ) == extensions.mNames.end() ) {
                    extensions.mNames.push_back( name );
                }
            }
        }

        return extensions;
    }

    /** What NGX is given of a texture. None says it isn't there. */
    static auto GetDlssResource( ITexture *texture, const bool isWritten ) -> NVSDK_NGX_Resource_VK {
        if ( !texture ) {
            return {};
        }

        constexpr VkImageSubresourceRange wholePicture{
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        };

        return NVSDK_NGX_Create_ImageView_Resource_VK( texture->GetNativeHandle( ObjectType::Vk_ImageView ), texture->GetNativeHandle( ObjectType::Vk_Image ),
            wholePicture, GetFormat( texture->GetFormat() ), texture->GetWidth(), texture->GetHeight(), isWritten );
    }
#endif

    auto GetDlssInstanceExtensions() -> DlssExtensions {
#if MIKOTO_ENABLE_DLSS
        return CollectExtensions( []( const NVSDK_NGX_FeatureDiscoveryInfo &info, u32 &count, VkExtensionProperties *&properties ) {
            return NVSDK_NGX_VULKAN_GetFeatureInstanceExtensionRequirements( &info, &count, &properties );
        } );
#else
        return {};
#endif
    }

    auto GetDlssDeviceExtensions( const VkInstance instance, const VkPhysicalDevice physical ) -> DlssExtensions {
#if MIKOTO_ENABLE_DLSS
        if ( !IsNvidia( physical ) ) {
            return {};
        }

        return CollectExtensions( [&]( const NVSDK_NGX_FeatureDiscoveryInfo &info, u32 &count, VkExtensionProperties *&properties ) {
            return NVSDK_NGX_VULKAN_GetFeatureDeviceExtensionRequirements( instance, physical, &info, &count, &properties );
        } );
#else
        static_cast<void>( instance );
        static_cast<void>( physical );
        return {};
#endif
    }

    auto StartDlss( DlssContext &context, const VkInstance instance, const VkPhysicalDevice physical, const VkDevice device, const bool hasExtensions ) -> void {
#if MIKOTO_ENABLE_DLSS
        if ( !hasExtensions || !IsNvidia( physical ) ) {
            context.SetUnavailable( "DLSS needs an NVIDIA RTX card and its Vulkan extensions." );
            return;
        }

        context.Initialize( {
            .mInitialize = [=]( const std::filesystem::path &cache, const std::filesystem::path &runtimes ) {
                const wchar_t *paths[]{ runtimes.c_str() };
                NVSDK_NGX_FeatureCommonInfo common{};
                common.PathListInfo.Path = paths;
                common.PathListInfo.Length = 1;

                return static_cast<u32>( NVSDK_NGX_VULKAN_Init_with_ProjectID( kDlssProjectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, kDlssEngineVersion, cache.c_str(),
                    instance, physical, device, vkGetInstanceProcAddr, vkGetDeviceProcAddr, &common ) );
            },
            .mShutdown = [=] { return static_cast<u32>( NVSDK_NGX_VULKAN_Shutdown1( device ) ); },
            .mIsSupported = [=]( const DlssKind kind, const std::filesystem::path &runtimes ) {
                const wchar_t *paths[]{ runtimes.c_str() };
                NVSDK_NGX_FeatureCommonInfo common{};
                common.PathListInfo.Path = paths;
                common.PathListInfo.Length = 1;
                const auto info{ GetDlssDiscoveryInfo( kind, common ) };
                NVSDK_NGX_FeatureRequirement requirement{};
                const auto result{ NVSDK_NGX_VULKAN_GetFeatureRequirements( instance, physical, &info, &requirement ) };
                return NVSDK_NGX_SUCCEED( result ) && requirement.FeatureSupported == NVSDK_NGX_FeatureSupportResult_Supported;
            },
            .mGetCapabilityParameters = []( NVSDK_NGX_Parameter **parameters ) { return static_cast<u32>( NVSDK_NGX_VULKAN_GetCapabilityParameters( parameters ) ); },
            .mAllocateParameters = []( NVSDK_NGX_Parameter **parameters ) { return static_cast<u32>( NVSDK_NGX_VULKAN_AllocateParameters( parameters ) ); },
            .mDestroyParameters = []( NVSDK_NGX_Parameter *parameters ) { return static_cast<u32>( NVSDK_NGX_VULKAN_DestroyParameters( parameters ) ); },
            .mReleaseFeature = []( NVSDK_NGX_Handle *handle ) { return static_cast<u32>( NVSDK_NGX_VULKAN_ReleaseFeature( handle ) ); },
        } );
#else
        static_cast<void>( instance );
        static_cast<void>( physical );
        static_cast<void>( device );
        static_cast<void>( hasExtensions );
        context.SetUnavailable( "DLSS is not part of this build." );
#endif
    }

    auto CreateDlssFeature( DlssFeature &feature, DlssContext &context, const VkDevice device, const VkCommandBuffer commands,
        const DlssFeatureDescription &description ) -> bool {
        return feature.Initialize( context, description, [&]( NVSDK_NGX_Parameter *parameters, NVSDK_NGX_Handle **handle ) -> u32 {
#if MIKOTO_ENABLE_DLSS
            if ( description.mKind == DlssKind::eRayReconstruction ) {
                auto create{ GetRayReconstructionCreation( description ) };
                return NGX_VULKAN_CREATE_DLSSD_EXT1( device, commands, kDlssGpuNodeMask, kDlssGpuNodeMask, handle, parameters, &create );
            }

            auto create{ GetAntiAliasingCreation( description ) };
            return NGX_VULKAN_CREATE_DLSS_EXT1( device, commands, kDlssGpuNodeMask, kDlssGpuNodeMask, handle, parameters, &create );
#else
            static_cast<void>( device );
            static_cast<void>( commands );
            static_cast<void>( parameters );
            static_cast<void>( handle );
            return 0;
#endif
        } );
    }

    auto EvaluateDlss( DlssFeature &feature, const VkCommandBuffer commands, const DenoiserDispatch &dispatch ) -> DlssResult {
        return feature.Evaluate( [&]( NVSDK_NGX_Parameter *parameters, NVSDK_NGX_Handle *handle ) -> u32 {
#if MIKOTO_ENABLE_DLSS
            auto color{ GetDlssResource( dispatch.mColor, false ) };
            auto depth{ GetDlssResource( dispatch.mDepth, false ) };
            auto motion{ GetDlssResource( dispatch.mMotion, false ) };
            auto output{ GetDlssResource( dispatch.mOutput, true ) };

            if ( feature.GetDescription().mKind == DlssKind::eAntiAliasing ) {
                NVSDK_NGX_VK_DLSS_Eval_Params evaluation{};
                evaluation.Feature.pInColor = &color;
                evaluation.Feature.pInOutput = &output;
                evaluation.pInDepth = &depth;
                evaluation.pInMotionVectors = &motion;
                SetDlssFrame( evaluation, dispatch.mFrame, feature.GetDescription() );

                auto exposure{ GetDlssResource( dispatch.mExposure, false ) };

                if ( dispatch.mExposure ) {
                    evaluation.pInExposureTexture = &exposure;
                    evaluation.InExposureScale = 1.0f;
                }

                return NGX_VULKAN_EVALUATE_DLSS_EXT( commands, handle, parameters, &evaluation );
            }

            auto diffuseAlbedo{ GetDlssResource( dispatch.mDiffuseAlbedo, false ) };
            auto specularAlbedo{ GetDlssResource( dispatch.mSpecularAlbedo, false ) };
            auto normalRoughness{ GetDlssResource( dispatch.mNormalRoughness, false ) };
            auto specularHitDistance{ GetDlssResource( dispatch.mSpecularHitDistance, false ) };

            NVSDK_NGX_VK_DLSSD_Eval_Params evaluation{};
            evaluation.pInColor = &color;
            evaluation.pInDiffuseAlbedo = &diffuseAlbedo;
            evaluation.pInSpecularAlbedo = &specularAlbedo;
            evaluation.pInNormals = &normalRoughness;
            evaluation.pInRoughness = &normalRoughness;
            evaluation.pInDepth = &depth;
            evaluation.pInMotionVectors = &motion;
            evaluation.pInSpecularHitDistance = &specularHitDistance;
            evaluation.pInOutput = &output;
            evaluation.pInWorldToViewMatrix = const_cast<f32 *>( dispatch.mFrame.mWorldToView.data() );
            evaluation.pInViewToClipMatrix = const_cast<f32 *>( dispatch.mFrame.mViewToClip.data() );
            SetDlssFrame( evaluation, dispatch.mFrame, feature.GetDescription() );
            return NGX_VULKAN_EVALUATE_DLSSD_EXT( commands, handle, parameters, &evaluation );
#else
            static_cast<void>( commands );
            static_cast<void>( dispatch );
            static_cast<void>( parameters );
            static_cast<void>( handle );
            return 0;
#endif
        } );
    }
}// namespace mikoto::renderer::vulkan
