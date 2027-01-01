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

#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_BLOOM_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_BLOOM_MODULE_HH

#include <EASTL/fixed_vector.h>
#include <EASTL/string.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Postprocess/Bloom.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {
    class FrameGraph;
    struct CompatibilityTargets;

    /** The light around bright things: the forward renderer's pyramid, down and up again, in fragment shaders. */
    class CompatibilityBloomModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Bloom" };

        /** Adds the passes between the scene and tone mapping, and names their result in the targets. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

        /** Wakes the passes, if these settings spread any light. */
        auto Prepare( FrameGraph &graph, const BloomSettings &settings, core::f32 exposure ) -> void;

    private:
        // [Internal constants]
        static constexpr core::usize kLevels{ 7 };

        // [Internal types]
        struct Level {
            rhi::Extent2D mSize{};
            FGTextureHandle mImage{};
            FGTextureHandle mResult{}; // with the light of the smaller levels; the smallest is its own
        };

    private:
        eastl::fixed_vector<Level, kLevels> mLevels{};
        eastl::fixed_vector<eastl::string, 2 * kLevels> mPasses{};
        FGPipelineHandle mDownPipeline{};
        FGPipelineHandle mUpPipeline{};

        BloomSettings mSettings{};
        core::f32 mExposure{ 1.0f };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_BLOOM_MODULE_HH
