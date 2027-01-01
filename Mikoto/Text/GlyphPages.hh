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

#ifndef MIKOTO_TEXT_GLYPH_PAGES_HH
#define MIKOTO_TEXT_GLYPH_PAGES_HH

#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Graphics/Modules/Gui/Font.hh>

namespace mikoto::text {

    class FontFace;

    /** The most characters one joined emoji has. */
    inline constexpr core::usize kMaxEmojiSequence{ 64 };

    /** Pixels to upload to a texture. */
    struct TexelData {
        core::u32 mWidth{};
        core::u32 mHeight{};
        eastl::vector<core::ubyte> mPixels{};
    };

    /** Glyphs prepared on the processor and the textures they are drawn from. FontFactory uploads them. */
    struct GlyphPageData {
        /** Outlines: SlugHorn's curves and bands, and every curve in a plain list for distances. */
        TexelData mCurves{}; /**< RGBA32F */
        TexelData mBands{}; /**< RG16UI */
        TexelData mStrokeCurves{}; /**< RGBA32F */

        /** Colour glyphs, premultiplied RGBA8. */
        TexelData mColor{};

        eastl::vector<graphics::FontGlyph> mGlyphs{};
    };

    /** An emoji to draw into the atlas. */
    struct ColorGlyphRequest {
        core::u32 mGlyphKey{};
        eastl::vector<core::u32> mSequence{};
    };

    /**
     * Turns the outlines of characters into Slug's curves and bands. Characters the font lacks are left
     * out; graphics::kMissingGlyph asks for the box a font shows in their place.
     */
    MKT_NODISCARD auto GenerateOutlineGlyphs( FontFace &face, eastl::span<const core::u32> codepoints ) -> GlyphPageData;

    /** Shapes whole emoji sequences and draws their bitmaps side by side. Sequences the font can't join are left out. */
    MKT_NODISCARD auto GenerateColorGlyphs( FontFace &face, core::f32 pixelSize, eastl::span<const ColorGlyphRequest> requests ) -> GlyphPageData;

    /** Draws a few characters in white on black, for a font's thumbnail. */
    MKT_NODISCARD auto DrawFontSample( FontFace &face, eastl::string_view text, core::u32 pixelSize ) -> TexelData;
}// namespace mikoto::text

#endif// MIKOTO_TEXT_GLYPH_PAGES_HH
