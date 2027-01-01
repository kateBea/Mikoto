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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_CAPTURE_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_CAPTURE_MODULE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    /**
     * Saves the presented image to a PNG file, once per request.
     *
     * The copy pass sits after presentation and before the info overlay, so the file shows the
     * scene without the statistics panel. It records nothing until a request is armed: arming
     * happens on the render thread before the graph executes, and registers a one-shot readback
     * that runs when that frame's submission has finished on the GPU.
     */
    class CaptureModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Capture" };

        explicit CaptureModule( rhi::RenderResolution resolution );

        auto RegisterCapture( FrameGraph &graph ) -> void;

        /** Arms the copy of the next executed frame. False while a capture is in flight. */
        MKT_NODISCARD auto Arm( FrameGraph &graph, const CaptureRequest &request ) -> bool;

    private:
        // [Internal constants]

        // The presented image is BGRA8.
        static constexpr core::u32 kBytesPerPixel{ 4 };

    private:
        // [Internal usage]
        auto WriteFile( const FGResourceManager &resources ) -> void;

    private:
        CaptureRequest mRequest{};

        FGTextureHandle mSource{};
        FGBufferHandle mReadback{};

        rhi::RenderResolution mResolution{};

        bool mArmed{};
        bool mInFlight{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_CAPTURE_MODULE_HH
