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

#ifndef MIKOTO_RENDERER_RHI_DLSS_HH
#define MIKOTO_RENDERER_RHI_DLSS_HH

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Denoiser.hh>

// NVIDIA's SDK is only there in builds with DLSS.
struct NVSDK_NGX_Handle;
struct NVSDK_NGX_Parameter;

namespace mikoto::renderer::rhi {

    /** What DLSS is asked for. */
    enum class DlssKind : core::u32 {
        eRayReconstruction, /**< turns noisy path-traced light into a clean picture */
        eAntiAliasing,      /**< "DLAA": super resolution at the picture's own size */
        eCount,
    };

    enum class DlssSupport {
        eDisabled,
        ePreparing,
        eUnavailable,
        eAvailable,
        eFailed,
    };

    struct DlssCapabilities {
        DlssSupport mSupport{ DlssSupport::eDisabled };
        std::string mMessage{};
    };

    struct DlssInputSizes {
        core::uint2 mOptimal{};
        core::uint2 mMinimum{};
        core::uint2 mMaximum{};
        DlssSupport mSupport{ DlssSupport::eUnavailable };
    };

    /**
     * NGX's functions for one graphics API and device, which differ in name and in how they get the device.
     * Each gives back an NVSDK_NGX_Result as a number.
     */
    struct DlssApi {
        // The library. The folder is where it keeps its files; the runtimes lie beside the program.
        std::function<core::u32( const std::filesystem::path &cache, const std::filesystem::path &runtimes )> mInitialize{};
        std::function<core::u32()> mShutdown{};
        /** Whether the graphics card and its driver can do it. */
        std::function<bool( DlssKind kind, const std::filesystem::path &runtimes )> mIsSupported{};

        core::u32 ( *mGetCapabilityParameters )( NVSDK_NGX_Parameter ** ){};
        core::u32 ( *mAllocateParameters )( NVSDK_NGX_Parameter ** ){};
        core::u32 ( *mDestroyParameters )( NVSDK_NGX_Parameter * ){};
        core::u32 ( *mReleaseFeature )( NVSDK_NGX_Handle * ){};
    };

    /** One NGX context per device, shared by all scene and game views. It starts on a worker. */
    class DlssContext final {
    public:
        DlssContext();

        auto Shutdown() -> void;
        auto Initialize( DlssApi api ) -> void;
        /** Says why there is none. */
        auto SetUnavailable( std::string reason ) -> void;

        /** Polls without waiting. */
        MKT_NODISCARD auto GetCapabilities( DlssKind kind ) -> DlssCapabilities;
        MKT_NODISCARD auto GetInputSizes( core::uint2 output ) -> DlssInputSizes;

        ~DlssContext();

    private:
        // [Internal types]
        friend class DlssFeature;
        struct State;

    private:
        std::unique_ptr<State> mState{};
    };

    struct DlssFeatureDescription {
        DlssKind mKind{};
        core::u32 mPreset{}; /**< of ray reconstruction */
        core::uint2 mInputSize{};
        core::uint2 mOutputSize{};
    };

    enum class DlssResult {
        eSuccess,
        eBusy,
        eFailed,
    };

    /** One feature with its history, per view. */
    class DlssFeature final {
    public:
        /** Records what makes the feature. @returns An NVSDK_NGX_Result as a number. */
        using Creation = std::function<core::u32( NVSDK_NGX_Parameter *parameters, NVSDK_NGX_Handle **handle )>;
        /** Records one picture. @returns An NVSDK_NGX_Result as a number. */
        using Evaluation = std::function<core::u32( NVSDK_NGX_Parameter *parameters, NVSDK_NGX_Handle *handle )>;

        DlssFeature();

        /** The caller lets go of its feature once the graphics card is done with it; a worker releases it. */
        auto Shutdown() -> void;
        auto Initialize( DlssContext &context, const DlssFeatureDescription &description, const Creation &create ) -> bool;

        MKT_NODISCARD auto IsReady() const -> bool;
        MKT_NODISCARD auto GetError() const -> const std::string &;
        MKT_NODISCARD auto GetDescription() const -> const DlssFeatureDescription &;

        /** Never waits for another view's feature to be made: says eBusy instead. */
        MKT_NODISCARD auto Evaluate( const Evaluation &evaluate ) -> DlssResult;

        ~DlssFeature();

    private:
        // [Internal types]
        struct State;

    private:
        std::unique_ptr<State> mState{};
    };

    MKT_NODISCARD auto IsDlss( ImageDenoiserType type ) -> bool;
    MKT_NODISCARD auto GetDlssDescription( const DenoiserDescription &description ) -> DlssFeatureDescription;

    /** The sizes a denoiser takes, DLSS or not. */
    MKT_NODISCARD auto GetDenoiserInputSizes( DlssContext &context, const DenoiserDescription &description ) -> DenoiserInputSizes;
    MKT_NODISCARD auto GetDenoiserResult( DlssResult result ) -> DenoiserResult;

    /** Waits until the context says whether it is there, on the worker that makes denoisers. */
    MKT_NODISCARD auto WaitForDlss( DlssContext &context, DlssKind kind ) -> DlssCapabilities;
}

#endif// MIKOTO_RENDERER_RHI_DLSS_HH
