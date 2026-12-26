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

#ifndef MIKOTO_EDITOR_PANELS_REFERENCE_RENDER_PANEL_HH
#define MIKOTO_EDITOR_PANELS_REFERENCE_RENDER_PANEL_HH

#include <future>

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Material/OpenPbrTables.hh>

#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>

#include <Scene/SceneCamera.hh>

#include <Application/DenoiserBenchmark.hh>
#include <Application/ImageComparison.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Reference Render panel is made with. */
    struct ReferenceRenderPanelCreateInfo {
        EditorState *mState{};
        renderer::rhi::IGpuDevice *mDevice{};
        eastl::string mGroup{ "Rendering" };
        bool mIsToggleable{ true };
    };

    /**
     * Renders the open scene with the path tracer to a fixed sample count and compares it with a
     * golden image kept in the project.
     * The panel traces with its own renderer, from a copy of the editor camera ( or the
     * golden's ), without a denoiser, so the result is the accumulation alone. Goldens are OpenEXR
     * files under References/ in the project, with how they were rendered in their header. A
     * render is compared with HDR-FLIP and relative MSE; relative MSE is also sampled at every
     * power-of-two sample count, so the convergence plot shows whether the error falls as 1 / N.
     * Compare raster renders the same view with raster once its temporal filters have settled,
     * and compares that with the golden ( raster approximates the path tracer ). Compare denoisers
     * measures each of them against the golden ( DenoiserBenchmark ).
     */
    class ReferenceRenderPanel final : public Panel {
    public:
        explicit ReferenceRenderPanel( const ReferenceRenderPanelCreateInfo &description );

        auto OnRender( float timeStep ) -> void override;

        ~ReferenceRenderPanel() override;

    private:
        // [Internal types]
        enum class Phase : core::u32 { eIdle, eRendering, eComparing, eDone };
        enum class CaptureKind : core::u32 { eNone, eCheckpoint, eFinal };
        enum class RenderMode : core::u32 { ePathTraced, eRaster, eDenoisers };

        // How a golden was rendered, kept in its EXR header.
        struct GoldenInfo {
            core::u32 mSamples{};
            core::float3 mPosition{};
            core::float3 mForward{};
            core::f32 mFieldOfView{};
        };

        // One point of the convergence plot.
        struct ConvergencePoint {
            core::f64 mSamples{};
            core::f64 mRelativeMse{};
        };

    private:
        // [Internal usage]
        auto DrawResults() -> void;
        auto DrawSettings() -> void;
        auto DrawProgress() -> void;
        auto DrawEnergyTables() -> void;

        auto Trace() -> void;
        auto StopRender() -> void;
        auto PollComparison() -> void;
        auto StartRender( RenderMode mode ) -> void;
        auto OnCaptured( renderer::ReferenceImage image ) -> void;

        auto LoadGolden() -> void;
        auto SaveGolden() -> void;
        auto ExportPbrt() -> void;

        MKT_NODISCARD auto GetGoldenPath() const -> filesystem::Path;
        MKT_NODISCARD auto GetResolution() const -> renderer::rhi::RenderResolution;

    private:
        EditorState *mState{};
        renderer::rhi::IGpuDevice *mDevice{};

        eastl::unique_ptr<renderer::ISceneRenderer> mRenderer{};
        renderer::rhi::RenderResolution mRendererResolution{};
        scene::SceneCamera mCamera{};

        // Settings
        eastl::string mName{};
        core::i32 mResolutionIndex{};
        core::i32 mTargetSamples{};
        core::i32 mSamplesPerFrame{};
        bool mUseGoldenCamera{ true };

        Phase mPhase{ Phase::eIdle };
        RenderMode mMode{ RenderMode::ePathTraced };
        core::u32 mRasterFrames{};
        DenoiserBenchmark mBenchmark{};
        CaptureKind mCapture{ CaptureKind::eNone };
        core::u32 mCaptureSamples{};
        core::u32 mNextCheckpoint{};

        eastl::optional<renderer::ReferenceImage> mGolden{};
        GoldenInfo mGoldenInfo{};
        eastl::string mGoldenError{};

        eastl::optional<renderer::ReferenceImage> mRender{};
        GoldenInfo mRenderInfo{};
        eastl::vector<ConvergencePoint> mConvergence{};

        std::future<ImageComparison> mPendingComparison{};
        eastl::optional<ImageComparison> mComparison{};
        eastl::string mComparisonError{};
        renderer::rhi::TextureHandle mErrorMap{};

        // OpenPBR's tables, read when their plot is first opened.
        eastl::optional<material::OpenPbrTables> mTables{};
        eastl::string mTablesError{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_PANELS_REFERENCE_RENDER_PANEL_HH
