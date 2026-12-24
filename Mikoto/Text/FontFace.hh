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

#ifndef MIKOTO_TEXT_FONT_FACE_HH
#define MIKOTO_TEXT_FONT_FACE_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

// FreeType's and HarfBuzz's own names for their handles.
struct FT_LibraryRec_;
struct FT_FaceRec_;
struct hb_font_t;
struct hb_buffer_t;

namespace mikoto::text {

    /** Lengths of a font in ems: times the font size they are pixels or metres. */
    struct FontMetrics {
        core::f32 mLineHeight{ 1.2f };
        core::f32 mAscender{ 1.0f };
        core::f32 mDescender{ -0.2f }; /**< negative: below the baseline */
    };

    /** Where a glyph's shape lies and how far it moves the next one, in ems, y up from the baseline. */
    struct GlyphBox {
        core::f32 mAdvance{};
        core::float4 mBounds{}; /**< left, bottom, right, top; all zero for a space */
    };

    /**
     * A font file open for reading: FreeType gives outlines and bitmaps, HarfBuzz kerning and joined
     * emoji. The file is read into memory, so it can be replaced on disk meanwhile. One thread at a time.
     */
    class FontFace final : public core::INonCopyable, public core::INonMoveable {
    public:
        /** Throws when the file is not a font.
         * @param weight The weight of a variable font ( 400 regular, 700 bold ); 0 keeps the file's own.
         */
        explicit FontFace( const char *path, core::f32 weight = 0.0f );

        /** Reads a file that is in memory already, and stays there as long as the face.
         * @param faceIndex The font to take from a collection.
         */
        explicit FontFace( eastl::span<const core::ubyte> file, core::u32 faceIndex = 0 );

        /** The space between two characters beyond their advances, in ems, negative when they move together. */
        MKT_NODISCARD auto GetKerning( core::u32 left, core::u32 right ) const -> core::f32;

        /** The glyph a character has, 0 when the font lacks it. */
        MKT_NODISCARD auto GetGlyphIndex( core::u32 codepoint ) const -> core::u32;

        /** Nothing when the font lacks the character. */
        MKT_NODISCARD auto GetGlyphBox( core::u32 codepoint ) const -> eastl::optional<GlyphBox>;

        MKT_NODISCARD auto GetMetrics() const -> const FontMetrics &;

        /** Whether glyphs have outlines; a font of bitmaps has none. */
        MKT_NODISCARD auto HasOutlines() const -> bool;
        MKT_NODISCARD auto HasColorGlyphs() const -> bool;

        MKT_NODISCARD auto GetFace() const -> FT_FaceRec_ *;
        MKT_NODISCARD auto GetShapingFont() const -> hb_font_t *;
        MKT_NODISCARD auto GetShapingBuffer() const -> hb_buffer_t *;

        ~FontFace();

    private:
        // [Internal usage]
        auto Open( eastl::span<const core::ubyte> file, core::u32 faceIndex, const char *name ) -> void;
        auto SetWeight( core::f32 weight ) -> void;
        auto Close() -> void;

    private:
        eastl::vector<core::ubyte> mFile{};

        FT_LibraryRec_ *mLibrary{};
        FT_FaceRec_ *mFace{};
        hb_font_t *mShapingFont{};
        hb_buffer_t *mShapingBuffer{};

        FontMetrics mMetrics{};
    };
}// namespace mikoto::text

#endif// MIKOTO_TEXT_FONT_FACE_HH
