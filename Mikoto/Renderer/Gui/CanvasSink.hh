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

#ifndef MIKOTO_RENDERER_GUI_CANVAS_SINK_HH
#define MIKOTO_RENDERER_GUI_CANVAS_SINK_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Gui/Canvas.hh>
#include <Renderer/Gui/CanvasText.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::renderer {

    /**
     * Takes the quads of canvases, sprites and text in the order they are drawn. What paints them doesn't know how a renderer hands
     * textures to its shaders: through tables of descriptors ( CanvasStream ), or a few slots for each draw ( FixedCanvasStream ).
     */
    class ICanvasSink {
    public:
        /**
         * Adds a quad that holds no letter.
         * @param picture What a sprite shows; empty for shapes.
         * @return False when there is no more room.
         */
        virtual auto AddQuad( const CanvasQuad &quad, const rhi::TextureHandle &picture ) -> bool = 0;

        /** Adds a text's quads ( AddTextQuads ). */
        virtual auto AddText( const CanvasText &text ) -> void = 0;

        /** How many quads still fit. */
        MKT_NODISCARD virtual auto GetFreeCount() const -> core::usize = 0;

        virtual ~ICanvasSink() = default;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_GUI_CANVAS_SINK_HH
