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

#ifndef MIKOTO_EDITOR_APPLICATION_DENOISER_BENCHMARK_HH
#define MIKOTO_EDITOR_APPLICATION_DENOISER_BENCHMARK_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/SceneRenderer.hh>

namespace mikoto::editor {
    /**
     * Measures every denoiser on one view: each renders it with 1, 4, 16 and 64 new samples per pixel and
     * frame, and is compared with a reference of the same size.
     *
     * The camera stands still and the noise changes every frame. What has a memory gets the frames to fill it;
     * the rest starts over each frame, as it would in motion.
     */
    class DenoiserBenchmark final {
    public:
        /** @param settings The view's own; the path tracer and the denoiser are set here. */
        auto Start( renderer::ISceneRenderer &renderer, const renderer::SceneRenderSettings &settings, renderer::ReferenceImage reference ) -> void;
        auto Stop() -> void;

        /** Renders one frame and takes what it measured. */
        auto Update( renderer::ISceneRenderer &renderer, const renderer::ViewInputs &view ) -> void;

        auto Draw() const -> void;

        MKT_NODISCARD auto IsRunning() const -> bool;
        MKT_NODISCARD auto HasResults() const -> bool;
        /** From zero to one. */
        MKT_NODISCARD auto GetProgress() const -> core::f32;

    private:
        // [Internal types]
        struct Trial {
            renderer::DenoiserComparison mDenoiser{}; /**< eNoisy: none */
            core::u32 mSamples{};

            core::f32 mError{};   /**< relative MSE against the reference */
            core::f32 mFlicker{}; /**< relative MSE between two frames */
            core::f64 mMilliseconds{};
            bool mIsMeasured{};
        };

    private:
        // [Internal usage]
        auto BeginTrial( renderer::ISceneRenderer &renderer ) -> void;
        auto EndTrial( renderer::ISceneRenderer &renderer, bool isMeasured ) -> void;

    private:
        renderer::SceneRenderSettings mSettings{};
        renderer::ReferenceImage mReference{};
        eastl::vector<Trial> mTrials{};
        core::usize mCurrent{};
        core::u32 mFrames{};
        core::u32 mWaitedFrames{};
        bool mIsRunning{};
        bool mIsCapturing{};
        eastl::optional<renderer::ReferenceImage> mFirst{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_DENOISER_BENCHMARK_HH
