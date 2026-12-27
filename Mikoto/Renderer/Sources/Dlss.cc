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

// NGX discovery and initialization adapted from nvpro-samples/vk_gltf_renderer:
// https://github.com/nvpro-samples/vk_gltf_renderer/blob/8c0ef8357b19acd05f5ae988a6c9cb912f39909b/src/dlss_wrapper.cpp

#include <array>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <future>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

#include <Renderer/Rhi/DlssSdk.hh>

namespace mikoto::renderer::rhi {

    using namespace mikoto::core;

    static constexpr usize kDlssKindCount{ static_cast<usize>( DlssKind::eCount ) };

#if MIKOTO_ENABLE_DLSS
    static constexpr usize kMaximumWindowsPath{ 32768 };

    auto GetDlssMutex() -> std::mutex & {
        static std::mutex mutex{};
        return mutex;
    }

    auto GetDlssDiscoveryInfo( const DlssKind kind, const NVSDK_NGX_FeatureCommonInfo &common ) -> NVSDK_NGX_FeatureDiscoveryInfo {
        return NVSDK_NGX_FeatureDiscoveryInfo{
            .SDKVersion = NVSDK_NGX_Version_API,
            .FeatureID = kind == DlssKind::eRayReconstruction ? NVSDK_NGX_Feature_RayReconstruction : NVSDK_NGX_Feature_SuperSampling,
            .Identifier = {
                .IdentifierType = NVSDK_NGX_Application_Identifier_Type_Project_Id,
                .v = {
                    .ProjectDesc = {
                        .ProjectId = kDlssProjectId,
                        .EngineType = NVSDK_NGX_ENGINE_TYPE_CUSTOM,
                        .EngineVersion = kDlssEngineVersion,
                    },
                },
            },
            .ApplicationDataPath = L".",
            .FeatureInfo = &common,
        };
    }

    auto GetRayReconstructionCreation( const DlssFeatureDescription &description ) -> NVSDK_NGX_DLSSD_Create_Params {
        NVSDK_NGX_DLSSD_Create_Params create{};
        create.InWidth = description.mInputSize.x;
        create.InHeight = description.mInputSize.y;
        create.InTargetWidth = description.mOutputSize.x;
        create.InTargetHeight = description.mOutputSize.y;
        create.InPerfQualityValue = NVSDK_NGX_PerfQuality_Value_MaxQuality;
        create.InDenoiseMode = NVSDK_NGX_DLSS_Denoise_Mode_DLUnified;
        create.InRoughnessMode = NVSDK_NGX_DLSS_Roughness_Mode_Packed;
        create.InUseHWDepth = NVSDK_NGX_DLSS_Depth_Type_Linear;
        create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_IsHDR | NVSDK_NGX_DLSS_Feature_Flags_MVLowRes;
        return create;
    }

    auto GetAntiAliasingCreation( const DlssFeatureDescription &description ) -> NVSDK_NGX_DLSS_Create_Params {
        NVSDK_NGX_DLSS_Create_Params create{};
        create.Feature.InWidth = description.mInputSize.x;
        create.Feature.InHeight = description.mInputSize.y;
        create.Feature.InTargetWidth = description.mOutputSize.x;
        create.Feature.InTargetHeight = description.mOutputSize.y;
        create.Feature.InPerfQualityValue = NVSDK_NGX_PerfQuality_Value_DLAA;
        create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_IsHDR | NVSDK_NGX_DLSS_Feature_Flags_MVLowRes;
        return create;
    }

    static auto GetErrorText( const char *what, const u32 result ) -> std::string {
        return std::string{ what } + ": NGX result " + std::to_string( result );
    }

    static auto Succeeds( const u32 result ) -> bool {
        return NVSDK_NGX_SUCCEED( static_cast<NVSDK_NGX_Result>( result ) );
    }

    /** NGX while it runs. */
    struct NativeContext {
        DlssApi mApi{};
        NVSDK_NGX_Parameter *mParameters{};
        std::array<DlssCapabilities, kDlssKindCount> mCapabilities{};
        bool mIsInitialized{};

        struct RetiredFeature {
            NVSDK_NGX_Handle *mHandle{};
            NVSDK_NGX_Parameter *mParameters{};
        };

        std::mutex mRetirementMutex{};
        std::condition_variable mRetirementSignal{};
        std::deque<RetiredFeature> mRetiredFeatures{};
        std::jthread mRetirementWorker{};

        auto Initialize() -> void;
        auto RetireFeature( const RetiredFeature &feature ) -> void;
        auto ProcessRetirements( const std::stop_token &stop ) -> void;

        MKT_NODISCARD auto GetCapabilities( DlssKind kind, const std::filesystem::path &runtimes ) const -> DlssCapabilities;

        ~NativeContext();
    };

    NativeContext::~NativeContext() {
        if ( mRetirementWorker.joinable() ) {
            mRetirementWorker.request_stop();
            mRetirementSignal.notify_all();
            mRetirementWorker.join();
        }

        const std::lock_guard lock{ GetDlssMutex() };

        if ( mParameters ) {
            static_cast<void>( mApi.mDestroyParameters( mParameters ) );
        }

        if ( mIsInitialized ) {
            static_cast<void>( mApi.mShutdown() );
        }
    }

    auto NativeContext::Initialize() -> void {
        // Absolute paths work even when the launcher uses another working directory.
        std::array<wchar_t, kMaximumWindowsPath> executable{};
        const auto length{ GetModuleFileNameW( nullptr, executable.data(), static_cast<DWORD>( executable.size() ) ) };
        const auto runtimes{ std::filesystem::path{ std::wstring{ executable.data(), length } }.parent_path() };
        const auto cache{ std::filesystem::temp_directory_path() / L"Mikoto" / L"NGX" };
        std::filesystem::create_directories( cache );

        const auto fail{ [this]( const std::string &message ) {
            mCapabilities.fill( { .mSupport = DlssSupport::eFailed, .mMessage = message } );
        } };

        const std::lock_guard lock{ GetDlssMutex() };

        if ( const auto result{ mApi.mInitialize( cache, runtimes ) }; !Succeeds( result ) ) {
            fail( GetErrorText( "DLSS could not start", result ) );
            return;
        }

        mIsInitialized = true;

        if ( const auto result{ mApi.mGetCapabilityParameters( &mParameters ) }; !Succeeds( result ) || !mParameters ) {
            fail( GetErrorText( "DLSS could not say what it supports", result ) );
            return;
        }

        for ( usize kind{}; kind < kDlssKindCount; ++kind ) {
            mCapabilities[kind] = GetCapabilities( static_cast<DlssKind>( kind ), runtimes );
        }

        mRetirementWorker = std::jthread{ [this]( const std::stop_token &stop ) { ProcessRetirements( stop ); } };
    }

    // A graphics card that can do it may still have an old driver, or the runtime may be missing.
    auto NativeContext::GetCapabilities( const DlssKind kind, const std::filesystem::path &runtimes ) const -> DlssCapabilities {
        const bool isReconstruction{ kind == DlssKind::eRayReconstruction };
        const std::string name{ isReconstruction ? "DLSS Ray Reconstruction" : "DLAA" };

        if ( !mApi.mIsSupported( kind, runtimes ) ) {
            return { .mSupport = DlssSupport::eUnavailable, .mMessage = name + " isn't available on this graphics card or driver." };
        }

        int needsUpdate{};
        int available{};
        static_cast<void>( mParameters->Get( isReconstruction ? NVSDK_NGX_Parameter_SuperSamplingDenoising_NeedsUpdatedDriver : NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &needsUpdate ) );

        if ( needsUpdate != 0 ) {
            return { .mSupport = DlssSupport::eUnavailable, .mMessage = name + " needs a newer NVIDIA driver." };
        }

        const auto result{ mParameters->Get( isReconstruction ? NVSDK_NGX_Parameter_SuperSamplingDenoising_Available : NVSDK_NGX_Parameter_SuperSampling_Available, &available ) };

        if ( NVSDK_NGX_FAILED( result ) || available == 0 ) {
            return { .mSupport = DlssSupport::eUnavailable, .mMessage = name + " isn't available on this graphics card or driver." };
        }

        return { .mSupport = DlssSupport::eAvailable, .mMessage = name + " is supported." };
    }

    auto NativeContext::RetireFeature( const RetiredFeature &feature ) -> void {
        {
            const std::lock_guard lock{ mRetirementMutex };
            mRetiredFeatures.push_back( feature );
        }

        mRetirementSignal.notify_one();
    }

    auto NativeContext::ProcessRetirements( const std::stop_token &stop ) -> void {
        while ( true ) {
            RetiredFeature retired{};
            {
                std::unique_lock lock{ mRetirementMutex };
                mRetirementSignal.wait( lock, [&] { return stop.stop_requested() || !mRetiredFeatures.empty(); } );

                if ( mRetiredFeatures.empty() ) {
                    return;
                }

                retired = mRetiredFeatures.front();
                mRetiredFeatures.pop_front();
            }

            const std::lock_guard lock{ GetDlssMutex() };

            if ( retired.mHandle ) {
                static_cast<void>( mApi.mReleaseFeature( retired.mHandle ) );
            }

            if ( retired.mParameters ) {
                static_cast<void>( mApi.mDestroyParameters( retired.mParameters ) );
            }
        }
    }
#endif

    struct DlssContext::State {
        std::mutex mMutex{};
        std::array<DlssCapabilities, kDlssKindCount> mCapabilities{};
        std::map<u64, DlssInputSizes> mInputSizes{};

#if MIKOTO_ENABLE_DLSS
        std::shared_ptr<NativeContext> mNative{};
        std::future<std::shared_ptr<NativeContext>> mInitialization{};
#endif
    };

    DlssContext::DlssContext()
        : mState{ std::make_unique<State>() } {
    }

    DlssContext::~DlssContext() {
        Shutdown();
    }

    auto DlssContext::Initialize( DlssApi api ) -> void {
#if MIKOTO_ENABLE_DLSS
        const std::lock_guard lock{ mState->mMutex };

        if ( mState->mInitialization.valid() || mState->mNative ) {
            return;
        }

        mState->mInputSizes.clear();
        mState->mCapabilities.fill( { .mSupport = DlssSupport::ePreparing, .mMessage = "Preparing DLSS." } );
        mState->mInitialization = std::async( std::launch::async, [api = std::move( api )] {
            auto native{ std::make_shared<NativeContext>() };
            native->mApi = api;
            native->Initialize();
            return native;
        } );
#else
        static_cast<void>( api );
#endif
    }

    auto DlssContext::SetUnavailable( std::string reason ) -> void {
        const std::lock_guard lock{ mState->mMutex };
        mState->mCapabilities.fill( { .mSupport = DlssSupport::eUnavailable, .mMessage = std::move( reason ) } );
    }

    auto DlssContext::Shutdown() -> void {
        const std::lock_guard lock{ mState->mMutex };
#if MIKOTO_ENABLE_DLSS
        // The device waits for the worker before it goes. Changes of scene or denoiser never do.
        if ( mState->mInitialization.valid() ) {
            try {
                mState->mNative = mState->mInitialization.get();
            } catch ( const std::exception & ) {
            }
        }

        mState->mNative.reset();
#endif
        mState->mCapabilities.fill( {} );
    }

    auto DlssContext::GetCapabilities( const DlssKind kind ) -> DlssCapabilities {
        const std::lock_guard lock{ mState->mMutex };
#if MIKOTO_ENABLE_DLSS
        if ( mState->mInitialization.valid() && mState->mInitialization.wait_for( std::chrono::seconds{ 0 } ) == std::future_status::ready ) {
            try {
                mState->mNative = mState->mInitialization.get();
                mState->mCapabilities = mState->mNative->mCapabilities;
            } catch ( const std::exception &error ) {
                mState->mCapabilities.fill( { .mSupport = DlssSupport::eFailed, .mMessage = error.what() } );
            }
        }
#endif
        return mState->mCapabilities[static_cast<usize>( kind )];
    }

    auto DlssContext::GetInputSizes( const uint2 output ) -> DlssInputSizes {
        DlssInputSizes sizes{
            .mOptimal = output,
            .mMinimum = output,
            .mMaximum = output,
            .mSupport = GetCapabilities( DlssKind::eRayReconstruction ).mSupport,
        };

        if ( sizes.mSupport != DlssSupport::eAvailable ) {
            return sizes;
        }

#if MIKOTO_ENABLE_DLSS
        const auto key{ u64{ output.x } << 32 | output.y };
        std::shared_ptr<NativeContext> native{};
        {
            const std::lock_guard lock{ mState->mMutex };

            if ( const auto cached{ mState->mInputSizes.find( key ) }; cached != mState->mInputSizes.end() ) {
                return cached->second;
            }

            native = mState->mNative;
        }

        // Making another view's feature must not hold up the choice of a resolution: ask again next frame.
        const std::unique_lock sdkLock{ GetDlssMutex(), std::try_to_lock };

        if ( !sdkLock.owns_lock() ) {
            sizes.mSupport = DlssSupport::ePreparing;
            return sizes;
        }

        // Ray reconstruction's own callback: super resolution's recommends other sizes.
        auto *parameters{ native->mParameters };
        void *callback{};
        auto result{ parameters->Get( NVSDK_NGX_Parameter_DLSSDOptimalSettingsCallback, &callback ) };

        if ( NVSDK_NGX_SUCCEED( result ) && callback ) {
            parameters->Set( NVSDK_NGX_Parameter_Width, output.x );
            parameters->Set( NVSDK_NGX_Parameter_Height, output.y );
            parameters->Set( NVSDK_NGX_Parameter_PerfQualityValue, NVSDK_NGX_PerfQuality_Value_MaxQuality );
            result = reinterpret_cast<PFN_NVSDK_NGX_DLSS_GetOptimalSettingsCallback>( callback )( parameters );

            if ( NVSDK_NGX_SUCCEED( result ) ) {
                parameters->Get( NVSDK_NGX_Parameter_OutWidth, &sizes.mOptimal.x );
                parameters->Get( NVSDK_NGX_Parameter_OutHeight, &sizes.mOptimal.y );
                sizes.mMinimum = sizes.mOptimal;
                sizes.mMaximum = sizes.mOptimal;
                parameters->Get( NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Min_Render_Width, &sizes.mMinimum.x );
                parameters->Get( NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Min_Render_Height, &sizes.mMinimum.y );
                parameters->Get( NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Max_Render_Width, &sizes.mMaximum.x );
                parameters->Get( NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Max_Render_Height, &sizes.mMaximum.y );
            }
        }

        if ( NVSDK_NGX_FAILED( result ) || !callback ) {
            sizes.mSupport = DlssSupport::eUnavailable;
        }

        const std::lock_guard lock{ mState->mMutex };
        mState->mInputSizes[key] = sizes;
#endif
        return sizes;
    }

    struct DlssFeature::State {
        std::string mError{};
        DlssFeatureDescription mDescription{};

#if MIKOTO_ENABLE_DLSS
        std::shared_ptr<NativeContext> mNative{};
        NVSDK_NGX_Handle *mHandle{};
        NVSDK_NGX_Parameter *mParameters{};
#endif
    };

    DlssFeature::DlssFeature()
        : mState{ std::make_unique<State>() } {
    }

    DlssFeature::~DlssFeature() {
        Shutdown();
    }

    auto DlssFeature::Initialize( DlssContext &context, const DlssFeatureDescription &description, const Creation &create ) -> bool {
        Shutdown();
        mState->mError.clear();
        mState->mDescription = description;

#if MIKOTO_ENABLE_DLSS
        const auto capabilities{ context.GetCapabilities( description.mKind ) };

        if ( capabilities.mSupport != DlssSupport::eAvailable ) {
            mState->mError = capabilities.mMessage;
            return false;
        }

        {
            const std::lock_guard lock{ context.mState->mMutex };
            mState->mNative = context.mState->mNative;
        }

        // This takes a while and belongs to a worker. Views that draw meanwhile show their raw picture.
        const std::lock_guard lock{ GetDlssMutex() };
        auto result{ mState->mNative->mApi.mAllocateParameters( &mState->mParameters ) };

        if ( Succeeds( result ) ) {
            // Presets are baked in here, on this feature's own parameters: no view changes another's.
            if ( description.mKind == DlssKind::eRayReconstruction ) {
                for ( const auto *name: { NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_DLAA, NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_Quality,
                          NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_Balanced, NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_Performance,
                          NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_UltraPerformance } ) {
                    mState->mParameters->Set( name, description.mPreset );
                }
            }

            result = create( mState->mParameters, &mState->mHandle );
        }

        if ( !Succeeds( result ) ) {
            mState->mError = GetErrorText( "DLSS could not be made ready", result );
            return false;
        }

        return true;
#else
        static_cast<void>( context );
        static_cast<void>( create );
        mState->mError = "DLSS is not part of this build.";
        return false;
#endif
    }

    auto DlssFeature::Shutdown() -> void {
#if MIKOTO_ENABLE_DLSS
        if ( mState->mNative && ( mState->mHandle || mState->mParameters ) ) {
            mState->mNative->RetireFeature( { .mHandle = mState->mHandle, .mParameters = mState->mParameters } );
        }

        mState->mHandle = nullptr;
        mState->mParameters = nullptr;
        mState->mNative.reset();
#endif
    }

    auto DlssFeature::IsReady() const -> bool {
#if MIKOTO_ENABLE_DLSS
        return mState->mHandle != nullptr && mState->mError.empty();
#else
        return false;
#endif
    }

    auto DlssFeature::GetError() const -> const std::string & {
        return mState->mError;
    }

    auto DlssFeature::GetDescription() const -> const DlssFeatureDescription & {
        return mState->mDescription;
    }

    auto DlssFeature::Evaluate( const Evaluation &evaluate ) -> DlssResult {
#if MIKOTO_ENABLE_DLSS
        if ( !IsReady() ) {
            return DlssResult::eFailed;
        }

        const std::unique_lock lock{ GetDlssMutex(), std::try_to_lock };

        if ( !lock.owns_lock() ) {
            return DlssResult::eBusy;
        }

        if ( const auto result{ evaluate( mState->mParameters, mState->mHandle ) }; !Succeeds( result ) ) {
            mState->mError = GetErrorText( "DLSS could not work on a picture", result );
            return DlssResult::eFailed;
        }

        return DlssResult::eSuccess;
#else
        static_cast<void>( evaluate );
        return DlssResult::eFailed;
#endif
    }

    auto IsDlss( const ImageDenoiserType type ) -> bool {
        return type == ImageDenoiserType::eDlssRayReconstruction || type == ImageDenoiserType::eDlssAntiAliasing;
    }

    static auto GetDlssKind( const ImageDenoiserType type ) -> DlssKind {
        return type == ImageDenoiserType::eDlssAntiAliasing ? DlssKind::eAntiAliasing : DlssKind::eRayReconstruction;
    }

    auto GetDlssDescription( const DenoiserDescription &description ) -> DlssFeatureDescription {
        return {
            .mKind = GetDlssKind( description.mType ),
            .mPreset = static_cast<u32>( description.mPreset ),
            .mInputSize = description.mInputSize,
            .mOutputSize = description.mOutputSize,
        };
    }

    auto GetDenoiserInputSizes( DlssContext &context, const DenoiserDescription &description ) -> DenoiserInputSizes {
        DenoiserInputSizes sizes{
            .mOptimal = description.mOutputSize,
            .mMinimum = description.mOutputSize,
            .mMaximum = description.mOutputSize,
        };

        if ( !IsDlss( description.mType ) ) {
            return sizes;
        }

        const auto getSupport{ []( const DlssSupport support ) {
            return support == DlssSupport::ePreparing ? DenoiserSupport::ePreparing : support == DlssSupport::eAvailable ? DenoiserSupport::eAvailable : DenoiserSupport::eUnavailable;
        } };

        if ( description.mType == ImageDenoiserType::eDlssAntiAliasing ) {
            sizes.mSupport = getSupport( context.GetCapabilities( DlssKind::eAntiAliasing ).mSupport );
            return sizes;
        }

        const auto answer{ context.GetInputSizes( description.mOutputSize ) };
        return {
            .mOptimal = answer.mOptimal,
            .mMinimum = answer.mMinimum,
            .mMaximum = answer.mMaximum,
            .mSupport = getSupport( answer.mSupport ),
        };
    }

    auto GetDenoiserResult( const DlssResult result ) -> DenoiserResult {
        switch ( result ) {
            case DlssResult::eSuccess:
                return DenoiserResult::eSuccess;
            case DlssResult::eBusy:
                return DenoiserResult::eBusy;
            case DlssResult::eFailed:
                break;
        }

        return DenoiserResult::eFailed;
    }

    auto WaitForDlss( DlssContext &context, const DlssKind kind ) -> DlssCapabilities {
        auto capabilities{ context.GetCapabilities( kind ) };

        while ( capabilities.mSupport == DlssSupport::ePreparing ) {
            std::this_thread::sleep_for( std::chrono::milliseconds{ 1 } );
            capabilities = context.GetCapabilities( kind );
        }

        return capabilities;
    }
}// namespace mikoto::renderer::rhi
