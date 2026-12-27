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

#include <Core/Core.hh>
#include <Core/Platform.hh>
#include <Core/Types.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Renderer/Rhi/DlssSdk.hh>
#include <Renderer/Rhi/D3D12/D3D12Denoiser.hh>
#include <Renderer/Rhi/D3D12/D3D12Device.hh>
#include <Renderer/Rhi/D3D12/D3D12Texture.hh>

#if MIKOTO_ENABLE_DLSS
#include <nvsdk_ngx_helpers_d3d.h>
#include <nvsdk_ngx_helpers_dlssd_d3d.h>
#endif

namespace mikoto::renderer::d3d12 {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

#if MIKOTO_ENABLE_DLSS
    static auto GetResource( ITexture *texture ) -> ID3D12Resource * {
        return texture ? static_cast<ID3D12Resource *>( *core::checked_cast<Texture *>( texture ) ) : nullptr;
    }
#endif

    auto StartDlss( DlssContext &context, IDXGIAdapter *adapter, ID3D12Device *device ) -> void {
#if MIKOTO_ENABLE_DLSS
        DXGI_ADAPTER_DESC description{};

        if ( FAILED( adapter->GetDesc( &description ) ) || description.VendorId != kNvidiaVendorId ) {
            context.SetUnavailable( "DLSS needs an NVIDIA RTX card." );
            return;
        }

        context.Initialize( {
            .mInitialize = [=]( const std::filesystem::path &cache, const std::filesystem::path &runtimes ) {
                const wchar_t *paths[]{ runtimes.c_str() };
                NVSDK_NGX_FeatureCommonInfo common{};
                common.PathListInfo.Path = paths;
                common.PathListInfo.Length = 1;
                return static_cast<u32>( NVSDK_NGX_D3D12_Init_with_ProjectID( kDlssProjectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, kDlssEngineVersion, cache.c_str(), device, &common ) );
            },
            .mShutdown = [=] { return static_cast<u32>( NVSDK_NGX_D3D12_Shutdown1( device ) ); },
            .mIsSupported = [=]( const DlssKind kind, const std::filesystem::path &runtimes ) {
                const wchar_t *paths[]{ runtimes.c_str() };
                NVSDK_NGX_FeatureCommonInfo common{};
                common.PathListInfo.Path = paths;
                common.PathListInfo.Length = 1;
                const auto info{ GetDlssDiscoveryInfo( kind, common ) };
                NVSDK_NGX_FeatureRequirement requirement{};
                const auto result{ NVSDK_NGX_D3D12_GetFeatureRequirements( adapter, &info, &requirement ) };
                return NVSDK_NGX_SUCCEED( result ) && requirement.FeatureSupported == NVSDK_NGX_FeatureSupportResult_Supported;
            },
            .mGetCapabilityParameters = []( NVSDK_NGX_Parameter **parameters ) { return static_cast<u32>( NVSDK_NGX_D3D12_GetCapabilityParameters( parameters ) ); },
            .mAllocateParameters = []( NVSDK_NGX_Parameter **parameters ) { return static_cast<u32>( NVSDK_NGX_D3D12_AllocateParameters( parameters ) ); },
            .mDestroyParameters = []( NVSDK_NGX_Parameter *parameters ) { return static_cast<u32>( NVSDK_NGX_D3D12_DestroyParameters( parameters ) ); },
            .mReleaseFeature = []( NVSDK_NGX_Handle *handle ) { return static_cast<u32>( NVSDK_NGX_D3D12_ReleaseFeature( handle ) ); },
        } );
#else
        static_cast<void>( adapter );
        static_cast<void>( device );
        context.SetUnavailable( "DLSS is not part of this build." );
#endif
    }

    Denoiser::Denoiser( const DenoiserDescription &description )
        : DenoiserBase{ description } {
    }

    Denoiser::~Denoiser() {
        Destroy();
    }

    auto Denoiser::Initialize() -> void {
        if ( !IsDlss( mDescription.mType ) ) {
            mError = "This denoiser needs Vulkan.";
            return;
        }

#if MIKOTO_ENABLE_DLSS
        auto *device{ core::checked_cast<Device *>( GetOwningDevice() ) };
        auto &context{ device->GetDlssContext() };
        const auto description{ GetDlssDescription( mDescription ) };

        if ( const auto capabilities{ WaitForDlss( context, description.mKind ) }; capabilities.mSupport != DlssSupport::eAvailable ) {
            mError = capabilities.mMessage.c_str();
            return;
        }

        // A list of its own: this runs on the worker that makes denoisers, away from the frame's lists.
        ThrowIfFailed( device->GetDevice()->CreateCommandAllocator( D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS( &mCreationMemory ) ) );
        ThrowIfFailed( device->GetDevice()->CreateCommandList( 0, D3D12_COMMAND_LIST_TYPE_DIRECT, mCreationMemory.Get(), nullptr, IID_PPV_ARGS( &mCreationCommands ) ) );

        const bool isCreated{ mDlss.Initialize( context, description, [&]( NVSDK_NGX_Parameter *parameters, NVSDK_NGX_Handle **handle ) -> u32 {
            if ( description.mKind == DlssKind::eRayReconstruction ) {
                auto create{ GetRayReconstructionCreation( description ) };
                return NGX_D3D12_CREATE_DLSSD_EXT( mCreationCommands.Get(), kDlssGpuNodeMask, kDlssGpuNodeMask, handle, parameters, &create );
            }

            auto create{ GetAntiAliasingCreation( description ) };
            return NGX_D3D12_CREATE_DLSS_EXT( mCreationCommands.Get(), kDlssGpuNodeMask, kDlssGpuNodeMask, handle, parameters, &create );
        } ) };

        ThrowIfFailed( mCreationCommands->Close() );

        if ( !isCreated ) {
            mError = mDlss.GetError().c_str();
            return;
        }

        mIsCreationPending = true;
        mReady = true;
        mIsAllocated = true;
#else
        mError = "DLSS is not part of this build.";
#endif
    }

    auto Denoiser::SubmitCreation( ID3D12CommandQueue *queue ) -> bool {
        if ( !mReady ) {
            return false;
        }

        // The list that asks is submitted after this one, so its work comes after the feature is there.
        if ( mIsCreationPending ) {
            ID3D12CommandList *lists[]{ mCreationCommands.Get() };
            queue->ExecuteCommandLists( 1, lists );
            mIsCreationPending = false;
        }

        return true;
    }

    auto Denoiser::RecordEvaluation( ID3D12GraphicsCommandList *commands, const DenoiserDispatch &dispatch ) -> DenoiserResult {
        if ( !mReady || mIsCreationPending ) {
            return DenoiserResult::eUnavailable;
        }

        const auto evaluate{ [&]( NVSDK_NGX_Parameter *parameters, NVSDK_NGX_Handle *handle ) -> u32 {
#if MIKOTO_ENABLE_DLSS
            if ( mDlss.GetDescription().mKind == DlssKind::eAntiAliasing ) {
                NVSDK_NGX_D3D12_DLSS_Eval_Params evaluation{};
                evaluation.Feature.pInColor = GetResource( dispatch.mColor );
                evaluation.Feature.pInOutput = GetResource( dispatch.mOutput );
                evaluation.pInDepth = GetResource( dispatch.mDepth );
                evaluation.pInMotionVectors = GetResource( dispatch.mMotion );
                SetDlssFrame( evaluation, dispatch.mFrame, mDlss.GetDescription() );

                if ( dispatch.mExposure ) {
                    evaluation.pInExposureTexture = GetResource( dispatch.mExposure );
                    evaluation.InExposureScale = 1.0f;
                }

                return NGX_D3D12_EVALUATE_DLSS_EXT( commands, handle, parameters, &evaluation );
            }

            NVSDK_NGX_D3D12_DLSSD_Eval_Params evaluation{};
            evaluation.pInColor = GetResource( dispatch.mColor );
            evaluation.pInDiffuseAlbedo = GetResource( dispatch.mDiffuseAlbedo );
            evaluation.pInSpecularAlbedo = GetResource( dispatch.mSpecularAlbedo );
            evaluation.pInNormals = GetResource( dispatch.mNormalRoughness );
            evaluation.pInRoughness = GetResource( dispatch.mNormalRoughness );
            evaluation.pInDepth = GetResource( dispatch.mDepth );
            evaluation.pInMotionVectors = GetResource( dispatch.mMotion );
            evaluation.pInSpecularHitDistance = GetResource( dispatch.mSpecularHitDistance );
            evaluation.pInOutput = GetResource( dispatch.mOutput );
            evaluation.pInWorldToViewMatrix = const_cast<f32 *>( dispatch.mFrame.mWorldToView.data() );
            evaluation.pInViewToClipMatrix = const_cast<f32 *>( dispatch.mFrame.mViewToClip.data() );
            SetDlssFrame( evaluation, dispatch.mFrame, mDlss.GetDescription() );
            return NGX_D3D12_EVALUATE_DLSSD_EXT( commands, handle, parameters, &evaluation );
#else
            static_cast<void>( commands );
            static_cast<void>( dispatch );
            static_cast<void>( parameters );
            static_cast<void>( handle );
            return 0;
#endif
        } };

        const auto result{ GetDenoiserResult( mDlss.Evaluate( evaluate ) ) };

        if ( result == DenoiserResult::eFailed ) {
            mError = mDlss.GetError().c_str();
            mReady = false;
        }

        return result;
    }

    auto Denoiser::Destroy() -> void {
        mDlss.Shutdown();
        mCreationCommands.Reset();
        mCreationMemory.Reset();
        mReady = false;
        mIsAllocated = false;
    }
}

#endif
