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

#ifndef MIKOTO_GRAPHICS_DENOISER_HH
#define MIKOTO_GRAPHICS_DENOISER_HH

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Core/Types.hh>

#include <FrameGraph/FGTypes.hh>
#include <FrameGraph/FrameGraph.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class RayTracingModule;

    // =================================================
    // What a denoiser gets
    // =================================================

    /** The light to filter. mColor is the whole; the rest is the same light in parts, for denoisers that want it so. */
    struct DenoiserSignals {
        FGTextureHandle mColor{};

        FGTextureHandle mDiffuse{};  /**< distance of the bounce in w */
        FGTextureHandle mSpecular{}; /**< distance of the reflection in w */
        FGTextureHandle mBase{};     /**< what stays unfiltered; w zero: this pixel's light as a whole */

        MKT_NODISCARD auto GetTextures() const -> eastl::array<FGTextureHandle, 4> {
            return { mColor, mDiffuse, mSpecular, mBase };
        }
    };

    /** What the denoisers may know about the surface in each pixel, written once per frame ( PathTracing_DenoiserOutput ). */
    struct DenoiserGuides {
        FGTextureHandle mDiffuseAlbedo{};
        /** What the surface reflects towards the camera, over all directions. */
        FGTextureHandle mSpecularAlbedo{};

        /** World-space normal, and perceptual roughness in w. */
        FGTextureHandle mNormalRoughness{};
        /** Meters along the view axis. */
        FGTextureHandle mDepth{};

        /** To the last frame: pixels in xy, change of depth in z. */
        FGTextureHandle mMotion{};
        /** How far a mirror ray goes from a smooth surface; zero where there is none. */
        FGTextureHandle mSpecularHitDistance{};

        MKT_NODISCARD auto GetTextures() const -> eastl::array<FGTextureHandle, 6> {
            return { mDiffuseAlbedo, mSpecularAlbedo, mNormalRoughness, mDepth, mMotion, mSpecularHitDistance };
        }
    };

    /** Debug attachments are selectable viewport outputs, independently of beauty composition. */
    struct DenoiserModuleInfo {
        FGTextureHandle mValidation{};
        bool mValidationReady{};
    };

    /** What ray-tracing shaders need to write the denoisers' frame. Mirrors DenoiserRayData in PathTracing_DenoiserOutput.slang. */
    struct DenoiserRayData {
        // This view and the last.
        core::float4x4 mViewProjection{ 1.0f };
        core::float4x4 mPreviousViewProjection{ 1.0f };
        core::float4 mViewDepth{};
        core::float4 mPreviousViewDepth{};

        // Bindless images.
        core::uint4 mSignalImages{};
        core::uint4 mGuideImages{};
        core::uint4 mMotionImages{};

        core::float4 mJitter{};  /**< where in the pixel rays go through; z nonzero with a last frame */
        core::uint4 mOptions{};  /**< x nonzero looks through clear surfaces */

        core::u64 mPreviousPositions{};
        core::u64 mLightProbes{};
        core::uint2 mSize{};
        core::u32 mFrameIndex{};
        core::u32 mHasLightProbes{};
    };

    /** One path per block of this many pixels and axis says whether light changed ( DenoiserLightChange_Comp ). */
    inline constexpr core::u32 kLightProbeBlock{ 5 };

    /** NRD's denoisers. */
    enum class DenoiserType : core::u32 {
        eReblur,
        eRelax
    };

    /** The denoising libraries. */
    enum class DenoiserBackend : core::u32 {
        eNrd,
        eOidn,
        eDlss,
        /** DLSS where it runs, else NRD. */
        eAutomatic
    };

    /** The real ones among DenoiserBackend. */
    inline constexpr core::usize kDenoiserBackendCount{ 3 };

    /** What a view shows left of the comparison's line. */
    enum class DenoiserComparison : core::u32 {
        eOff,
        eNoisy,
        eAccumulated, /**< every sample since the view last changed, unfiltered */
        eNrd,
        eOidn,
        eDlss
    };

    /** How long OIDN may take. */
    enum class OidnQuality : core::u32 {
        eFast,
        eBalanced,
        eHigh
    };

    /** How small the picture is before DLSS scales it up. */
    enum class DlssInputResolution : core::u32 {
        eNative,
        eOptimal,
        eMinimum,
        eMaximum,
    };

    /** Which denoiser cleans up ray tracing, and how. */
    struct DenoiserSettings {
        /**
         * Off by default: the denoiser runs every frame at full resolution and is a large share
         * of a path-traced frame. Projects that save it on keep it.
         */
        bool mEnabled{ false };

        // Backends.
        DenoiserBackend mBackend{ DenoiserBackend::eAutomatic };
        OidnQuality mOidnQuality{ OidnQuality::eHigh };
        DenoiserType mType{ DenoiserType::eReblur };

        // DLSS ray reconstruction.
        DlssInputResolution mDlssInputResolution{ DlssInputResolution::eNative };
        rhi::RayReconstructionPreset mDlssPreset{ rhi::RayReconstructionPreset::eDefault };

        /**
         * Guides describe what flat mirrors and clear glass show instead of the mirror itself, so its
         * picture stays sharp in motion.
         */
        bool mFollowsClearSurfaces{ true };

        /** A still view changes over to OIDN once it has this many samples per pixel; zero never does. Path tracing only. */
        core::u32 mHandOffSamples{ 64 };
        static constexpr core::u32 kMaxHandOffSamples{ 65536 };

        // NRD.
        core::u32 mHistoryFrames{ 30 };
        core::u32 mFastHistoryFrames{ 6 };
        core::u32 mAtrousIterations{ 5 };
        core::f32 mDisocclusionThreshold{ .01f };
        bool mAdaptiveSampling{ true };
        bool mResponsiveHistory{ true };
        bool mAntiFirefly{ true };

        // Set while running, never saved.
        bool mShowsGuides{}; /**< a view of the noisy picture or a guide is open: they are needed without a denoiser too */
        DenoiserComparison mComparison{};
        core::f32 mComparisonLine{ 0.5f }; /**< where it stands, from the left edge to the right */
        bool mValidation{}; /**< Runtime-only viewport selection; not serialized. */
        core::u32 mResetRevision{}; /**< Runtime-only reset command; not serialized. */

        auto Sanitize() -> void;

        /** Whether a denoiser runs, by itself, for still views or to be compared with. */
        MKT_NODISCARD auto Uses( DenoiserBackend backend ) const -> bool;

        /** Whether a denoiser in use follows surfaces from frame to frame. It needs a sharp picture: depth of field comes after it. */
        MKT_NODISCARD auto HasMemory() const -> bool;

        auto operator==( const DenoiserSettings & ) const -> bool = default;
    };

    // =================================================
    // A denoiser of the frame
    // =================================================

    /** The images a denoiser works on. Every denoiser of a view gets the same ones. */
    struct DenoiserFrame {
        DenoiserSignals mSignals{};
        DenoiserGuides mGuides{};

        /** The mean of the noisy picture since the view last changed; empty when no denoiser asks for it. */
        FGTextureHandle mAccumulated{};

        /** Where light changed, a pixel per kLightProbeBlock pixels; empty without ray queries. */
        FGTextureHandle mLightChange{};

        core::uint2 mInputSize{};
        core::uint2 mOutputSize{};
        bool mIsPathTracing{};
    };

    /** What changes from frame to frame. */
    struct DenoiserView {
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};
        const RayTracingModule *mRays{};

        /** What light is multiplied by before tone mapping. */
        core::f32 mExposure{ 1.0f };
        /** Where the raster picture lies on the film, in pixels. */
        core::float2 mFilmShift{};
        /** This frame's share of mAccumulated. */
        core::f32 mAccumulationWeight{ 1.0f };
        /** Whether the denoiser of still pictures is wanted. */
        bool mFiltersStillPicture{};
    };

    /** Turns a noisy frame into a clean one. */
    class IFrameDenoiser {
    public:
        /** Adds the denoiser's images and passes to the graph. */
        virtual auto Initialize( FrameGraph &graph, rhi::IGpuDevice &device, const DenoiserFrame &frame ) -> void = 0;
        virtual auto Shutdown() -> void = 0;

        virtual auto SetSettings( const DenoiserSettings &settings ) -> void = 0;
        virtual auto Prepare( const DenoiserView &view ) -> void = 0;

        /** The clean picture. Passes recorded after the denoiser may read it when HasOutput says so. */
        MKT_NODISCARD virtual auto GetOutput() const -> FGTextureHandle = 0;
        MKT_NODISCARD virtual auto HasOutput() const -> bool = 0;
        MKT_NODISCARD virtual auto GetError() const -> const eastl::string & = 0;

        virtual ~IFrameDenoiser() = default;
    };

    // =================================================
    // DLSS
    // =================================================

    /** DLSS Ray Reconstruction: denoises over time and scales the picture up. NVIDIA cards, Vulkan. */
    class DlssDenoiser final : public IFrameDenoiser {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Denoising" };

        DlssDenoiser();

        auto Initialize( FrameGraph &graph, rhi::IGpuDevice &device, const DenoiserFrame &frame ) -> void override;
        auto Shutdown() -> void override;

        auto SetSettings( const DenoiserSettings &settings ) -> void override;
        auto Prepare( const DenoiserView &view ) -> void override;

        MKT_NODISCARD auto GetOutput() const -> FGTextureHandle override;
        MKT_NODISCARD auto HasOutput() const -> bool override;
        MKT_NODISCARD auto GetError() const -> const eastl::string & override;

        ~DlssDenoiser() override;

    private:
        // [Internal types]
        struct State;

    private:
        eastl::unique_ptr<State> mState{};
        DenoiserSettings mSettings{};
    };

    // =================================================
    // NRD
    // =================================================

    /** NVIDIA's Real-Time Denoisers: filters diffuse and specular light apart, over time. Works on every card and API. */
    class NrdDenoiser final : public IFrameDenoiser {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Denoising" };

        NrdDenoiser();

        auto Initialize( FrameGraph &graph, rhi::IGpuDevice &device, const DenoiserFrame &frame ) -> void override;
        auto Shutdown() -> void override;

        auto SetSettings( const DenoiserSettings &settings ) -> void override;
        auto Prepare( const DenoiserView &view ) -> void override;

        MKT_NODISCARD auto GetOutput() const -> FGTextureHandle override;
        MKT_NODISCARD auto HasOutput() const -> bool override;
        MKT_NODISCARD auto GetError() const -> const eastl::string & override;

        ~NrdDenoiser() override;

    private:
        // [Internal types]
        struct State;

    private:
        // [Internal usage]
        auto CreateImages( FrameGraph &graph, const DenoiserFrame &frame ) -> void;
        auto CreatePipelines( FrameGraph &graph, rhi::IGpuDevice &device ) -> void;
        auto RegisterPack( FrameGraph &graph ) -> void;
        auto RegisterConfidence( FrameGraph &graph ) -> void;
        auto RegisterFilter( FrameGraph &graph, rhi::IGpuDevice &device ) -> void;
        auto RegisterComposite( FrameGraph &graph ) -> void;

        /** Averages the pictures of moving pixel samples, so edges come out smooth. */
        auto RegisterResolve( FrameGraph &graph ) -> void;

        /** Turns the library's dispatch list for this frame into the graph's own images. */
        auto CollectDispatches() -> void;

    private:
        eastl::unique_ptr<State> mState{};
        DenoiserSettings mSettings{};
    };

    // =================================================
    // Open Image Denoise
    // =================================================

    /** Intel's Open Image Denoise: filters one whole picture without a memory of the last, so it suits still views. */
    class OidnDenoiser final : public IFrameDenoiser {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Denoising" };

        OidnDenoiser();

        auto Initialize( FrameGraph &graph, rhi::IGpuDevice &device, const DenoiserFrame &frame ) -> void override;
        auto Shutdown() -> void override;

        auto SetSettings( const DenoiserSettings &settings ) -> void override;
        auto Prepare( const DenoiserView &view ) -> void override;

        MKT_NODISCARD auto GetOutput() const -> FGTextureHandle override;
        MKT_NODISCARD auto HasOutput() const -> bool override;
        MKT_NODISCARD auto GetError() const -> const eastl::string & override;

        ~OidnDenoiser() override;

    private:
        // [Internal types]
        struct State;

    private:
        eastl::unique_ptr<State> mState{};
        DenoiserSettings mSettings{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_DENOISER_HH
