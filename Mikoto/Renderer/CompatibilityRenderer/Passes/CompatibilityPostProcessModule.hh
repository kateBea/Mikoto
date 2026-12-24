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
#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_POST_PROCESS_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_POST_PROCESS_MODULE_HH

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {
    class FrameGraph;
    struct CompatibilityTargets;

    /** Tone mapping into the display format, then optional chromatic aberration. */
    class CompatibilityPostProcessModule {
    public:
        /** What the compatibility renderer does to the finished picture. */
        struct Settings {
            rhi::Color mClearColor{}; /**< Shown where the scene left alpha zero. */

            // Tone mapping.
            core::f32 mExposure{ 1.0f };
            core::f32 mGamma{ 2.2f };
            core::i32 mToneMapper{};

            // Chromatic aberration.
            core::f32 mAberrationIntensity{};
            core::f32 mAberrationStartOffset{};

            bool mOutputForPreview{};
        };

        /** Creates the display targets and registers the passes. Chromatic aberration is
         * registered only when targets.mAberrationEnabled.
         */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

        auto SetSettings( const Settings &settings ) -> void { mSettings = settings; }

        /** The image the editor overlays draw over: the last post effect's output. */
        MKT_NODISCARD static auto GetDisplay( const CompatibilityTargets &targets ) -> FGTextureHandle;

    private:
        Settings mSettings{};
        FGPipelineHandle mToneMapPipeline{};
        FGPipelineHandle mAberrationPipeline{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_POST_PROCESS_MODULE_HH
