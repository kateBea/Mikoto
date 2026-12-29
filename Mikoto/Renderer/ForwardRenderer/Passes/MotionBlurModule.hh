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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_MOTION_BLUR_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_MOTION_BLUR_MODULE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    /** Blurs what moved while the shutter was open, along the motion that TemporalModule finds. */
    class MotionBlurModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Motion blur" };

        explicit MotionBlurModule( rhi::RenderResolution resolution );

        /** The part of a frame that the shutter stays open, from 0 to 1. */
        auto SetShutter( core::f32 share ) -> void;

        /** After depth of field; what draws or reads the scene's picture after it gets the blurred one ( DepthOfFieldModuleInfo::mColor ). */
        auto RegisterPasses( FrameGraph &graph ) -> void;

    private:
        // [Internal usage]
        MKT_NODISCARD auto GetTileCount() const -> core::uint2;

    private:
        core::uint2 mSize{};
        core::f32 mShutter{};

        FGTextureHandle mTiles{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_MOTION_BLUR_MODULE_HH
