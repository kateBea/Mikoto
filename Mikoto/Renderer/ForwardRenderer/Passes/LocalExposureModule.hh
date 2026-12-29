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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_LOCAL_EXPOSURE_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_LOCAL_EXPOSURE_MODULE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::renderer {

    /** The grid that the tone mapping looks a pixel's surroundings up in. */
    struct LocalExposureModuleInfo {
        FGBufferHandle mCells{};
        FGTextureHandle mGrid{};
        FGTextureHandle mScratch{};
        FGSamplerHandle mSampler{};

        core::float2 mTiles{}; /**< The picture's size in tiles of the grid, with their fractions. */
    };

    /**
     * Finds how bright the surroundings of every pixel are, for ExposureSettings::mLocalShadows and
     * mLocalHighlights ( base/LocalExposure.slang ). The tone mapping uses it. Its passes only run while one
     * of the two is on.
     */
    class LocalExposureModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Post processing" };

        /**
         * @param size The picture's, in pixels.
         * @param picture What the tone mapping reads. The view's exposure passes come first.
         */
        auto RegisterPasses( FrameGraph &graph, const core::uint2 &size, FGTextureHandle picture ) -> void;
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_LOCAL_EXPOSURE_MODULE_HH
