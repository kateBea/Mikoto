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

#ifndef MIKOTO_RENDERER_GUI_CANVAS_TEXT_HH
#define MIKOTO_RENDERER_GUI_CANVAS_TEXT_HH

#include <EASTL/functional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Gui/Canvas.hh>
#include <Renderer/Text/Font.hh>

#include <Text/TextLayout.hh>
#include <Text/TextStyle.hh>

namespace mikoto::renderer {

    /** CanvasQuad::mKind holds a text's record above the kind ( Canvas_Helpers.slang ). */
    inline constexpr core::u32 kCanvasRecordShift{ 8 };

    /** A laid-out text to draw. */
    struct CanvasText {
        const Font *mFont{};
        const text::TextLayout *mLayout{};

        /** The layout's space to clip space. */
        core::float4x4 mTransform{ 1.0f };

        // As the text was laid out.
        core::f32 mSize{};
        bool mIsYDown{ true };

        text::TextStyle mStyle{};
        core::u32 mRecord{}; /**< 1 + its CanvasTextRecord, or 0 */
    };

    /**
     * Takes one quad of a text, with the page and glyph it shows. It completes what depends on how the
     * renderer binds textures: a colour glyph's mTexture, a letter's mGlyph.
     * @return False to leave out the rest of the text.
     */
    using CanvasTextSink = eastl::function<bool( CanvasQuad &quad, const GlyphPage &page, const FontGlyph &glyph )>;

    /** Gives shadows, glows and letters, in that order, so no letter's shadow falls on its neighbour. */
    auto AddTextQuads( const CanvasText &text, const CanvasTextSink &sink ) -> void;

    /** A rectangle of a flat space. */
    MKT_NODISCARD auto MakeCanvasRectangle( const core::float4x4 &transform, const CanvasRect &rectangle, const core::float4 &color ) -> CanvasQuad;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_GUI_CANVAS_TEXT_HH
