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

#ifndef MIKOTO_RENDERER_GUI_CANVAS_PAINTER_HH
#define MIKOTO_RENDERER_GUI_CANVAS_PAINTER_HH

#include <EASTL/string_view.h>

#include <EASTL/functional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Gui/Canvas.hh>
#include <Renderer/Gui/CanvasSink.hh>
#include <Renderer/Text/Font.hh>

namespace mikoto::renderer {

    /** Turns a canvas's widgets into quads, in painter order. */
    class CanvasPainter final {
    public:
        /** Gives what an actor's screen shows ( CanvasCommand::mPictureActor ); empty for nothing. */
        using PictureFinder = eastl::function<rhi::TextureHandle( core::u64 )>;

        /**
         * Adds what the canvas shows to the sink.
         * @param projection From canvas pixels to clip space.
         * @param rootSize The canvas's size in its own pixels ( Canvas::GetLayoutSize ).
         * @param findPicture Without it, images that show an actor's screen stay empty.
         */
        auto Paint( ICanvasSink &sink, const Canvas &canvas, const core::float4x4 &projection, const core::float2 &rootSize, const PictureFinder &findPicture = {} ) -> void;

    private:
        // [Internal types]
        enum class TextPlacement : core::u8 {
            eTopLeft,
            eCentred,
            eLeft /**< after the padding, vertically centred: options */
        };

        /** One widget while it is painted. */
        struct Widget {
            ICanvasSink &mSink;
            const CanvasCommand &mCommand;

            CanvasRect mRect{};
            core::float4x4 mTransform{ 1.0f };
            core::float4 mColor{};
            core::f32 mOpacity{ 1.0f };
            rhi::TextureHandle mPicture{}; /**< of an image */
        };

    private:
        // [Internal usage]
        auto PaintWidget( const Widget &widget ) -> void;
        auto PaintSlider( const Widget &widget ) const -> void;
        auto PaintStick( const Widget &widget ) const -> void;
        auto PaintLine( const Widget &widget ) const -> void;
        auto PaintDropdown( const Widget &widget ) -> void;
        auto PaintList( const Widget &widget ) -> void;

        /** An open dropdown's options, in a list hanging below its box. */
        auto PaintOptions( const Widget &widget ) -> void;

        static auto AddBox( const Widget &widget, const CanvasRect &box, core::float4 color, core::f32 rounding = 0.0f, core::f32 stroke = 0.0f ) -> void;
        static auto AddPicture( const Widget &widget, const rhi::TextureHandle &picture ) -> void;
        auto AddText( const Widget &widget, eastl::string_view text, const CanvasRect &box, TextPlacement placement, core::float4 color ) -> void;

    private:
        FontHandle mDefaultFont{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_GUI_CANVAS_PAINTER_HH
