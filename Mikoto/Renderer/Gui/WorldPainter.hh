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

#ifndef MIKOTO_RENDERER_GUI_WORLD_PAINTER_HH
#define MIKOTO_RENDERER_GUI_WORLD_PAINTER_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Gui/CanvasPainter.hh>
#include <Renderer/Gui/CanvasSink.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {

    /** Paints what games draw flat: sprites, tile maps and canvases. */
    class WorldPainter final {
    public:
        /** What stands in the world: sprites and tiles that the light leaves alone, by sorting order, then the world's canvases. */
        auto PaintWorld( ICanvasSink &sink, const scene::World &world, const scene::Camera &camera ) -> void;

        /** The canvases on the screen.
         * @param size The view as it is shown, in pixels. */
        auto PaintScreen( ICanvasSink &sink, const scene::World &world, const core::float2 &size ) -> void;

        /** Whether the world has anything for PaintWorld. */
        MKT_NODISCARD static auto HasWorldQuads( const scene::World &world ) -> bool;

    private:
        // [Internal usage]

        /** Canvases by their order, those of one kind. */
        auto PaintCanvases( ICanvasSink &sink, const scene::World &world, const scene::Camera *camera, const core::float2 &size, bool isOverlay ) -> void;

    private:
        CanvasPainter mPainter{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_GUI_WORLD_PAINTER_HH
