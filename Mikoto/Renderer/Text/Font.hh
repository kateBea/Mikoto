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

#ifndef MIKOTO_RENDERER_TEXT_FONT_HH
#define MIKOTO_RENDERER_TEXT_FONT_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Resource.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::asset {
    class FontFactory;
}

namespace mikoto::text {
    class FontFace;
}

namespace mikoto::renderer {

    /** The key of the box a font shows for characters it lacks. */
    inline constexpr core::u32 kMissingGlyph{ 0 };

    /** Whether a glyph has curves or colors. */
    enum class GlyphImageType : core::u32 {
        eOutline, /**< curves, drawn by Slug in the text's colour */
        eColor,  /**< a bitmap with colours of its own: emoji */
    };

    /** One glyph of a font. Lengths are in ems, y points up from the baseline. */
    struct FontGlyph {
        core::u32 mKey{}; /**< its character, or a number past Unicode for a joined emoji */
        core::u32 mPage{}; /**< index of its GlyphPage */
        GlyphImageType mImageType{ GlyphImageType::eOutline };
        core::f32 mAdvance{};

        core::float4 mBounds{};     /**< left, bottom, right, top */
        core::float4 mImageBounds{}; /**< a colour glyph's bitmap in its page: left, bottom, right, top from 0 to 1 */

        // An outline's curves in its page.
        core::float4 mBandTransform{};
        core::uint4 mBands{}; /**< first header texel ( x, y ), last band ( x, y ) */
        core::u32 mStrokeStart{};
        core::u32 mStrokeCount{};

        /** False for spaces, which only advance. */
        MKT_NODISCARD auto HasImage() const -> bool;
    };

    /** The textures a batch of glyphs is drawn from. Pages never change once made, so glyphs in flight stay valid. */
    struct GlyphPage {
        rhi::TextureHandle mCurves{};
        rhi::TextureHandle mBands{};
        rhi::TextureHandle mStrokeCurves{};
        rhi::TextureHandle mColor{};
    };

    /**
     * A font as text is drawn with it. Glyphs are made when a text first needs them ( FontFactory::EnsureGlyphs );
     * characters the font lacks come from its fallback fonts and are kept here like its own.
     */
    class Font final : public core::ReferenceCounted<Font> {
    public:
        Font( filesystem::Path path, core::f32 pixelSize );

        /** The asset: a font file, or a .mktfont that names one. */
        MKT_NODISCARD auto GetPath() const -> const filesystem::Path &;

        /** The font file itself. */
        MKT_NODISCARD auto GetFile() const -> const filesystem::Path &;
        MKT_NODISCARD auto GetName() const -> eastl::string_view;

        /** The size colour glyphs are drawn at, in pixels. Outlines have none. */
        MKT_NODISCARD auto GetSize() const -> core::f32;
        MKT_NODISCARD auto GetLineHeight() const -> core::f32;
        MKT_NODISCARD auto GetAscender() const -> core::f32;

        /** What two characters move together or apart, in ems; 0 for a pair no text had yet. */
        MKT_NODISCARD auto GetKerning( core::u32 left, core::u32 right ) const -> core::f32;

        /** The glyph of a character, null while it isn't made or no font has it. */
        MKT_NODISCARD auto FindGlyph( core::u32 key ) const -> const FontGlyph *;

        /** The glyph of a joined emoji, null when the emoji font can't join it. */
        MKT_NODISCARD auto FindColorGlyph( eastl::span<const core::u32> sequence ) const -> const FontGlyph *;

        /** What is shown in place of a character no font has. */
        MKT_NODISCARD auto GetFallbackGlyph() const -> const FontGlyph *;

        MKT_NODISCARD auto GetGlyphCount() const -> core::usize;
        MKT_NODISCARD auto GetPages() const -> eastl::span<const GlyphPage>;

        ~Font() override = default;

    private:
        // Made and filled by the factory.
        friend class asset::FontFactory;

    private:
        // Where it comes from.
        filesystem::Path mPath{};
        filesystem::Path mFile{};
        filesystem::Path mColorFontPath{};
        eastl::vector<filesystem::Path> mFallbackPaths{};
        core::f32 mWeight{};

        // Open while the font lives.
        eastl::shared_ptr<text::FontFace> mFace{};
        eastl::shared_ptr<text::FontFace> mColorFace{};

        core::f32 mPixelSize{};
        core::f32 mLineHeight{ 1.2f };
        core::f32 mAscender{ 1.0f };

        // Glyphs by key, and the characters asked for already, found or not.
        eastl::vector<GlyphPage> mPages{};
        ankerl::unordered_dense::map<core::u32, FontGlyph> mGlyphs{};
        ankerl::unordered_dense::set<core::u32> mRequested{};
        ankerl::unordered_dense::map<core::u64, core::f32> mKerning{};

        // Joined emoji: the whole sequence in UTF-32 to its glyph's key, or kMissingGlyph.
        ankerl::unordered_dense::map<eastl::string, core::u32> mColorGlyphs{};
        core::u32 mNextColorGlyph{ 0x110000 };// after the last character of Unicode
    };

    using FontHandle = core::Ref<Font>;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_TEXT_FONT_HH
