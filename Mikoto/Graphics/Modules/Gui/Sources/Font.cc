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

#include <Graphics/Modules/Gui/Font.hh>

namespace mikoto::graphics {

    static constexpr core::u32 kReplacementCharacter{ 0xFFFD };

    auto FontGlyph::HasImage() const -> bool {
        return mBounds.z > mBounds.x && mBounds.w > mBounds.y;
    }

    Font::Font( filesystem::Path path, core::f32 pixelSize )
        : mPath{ path },
          mFile{ eastl::move( path ) },
          mPixelSize{ pixelSize } {
    }

    auto Font::GetPath() const -> const filesystem::Path & {
        return mPath;
    }

    auto Font::GetFile() const -> const filesystem::Path & {
        return mFile;
    }

    auto Font::GetName() const -> eastl::string_view {
        return mPath.GetStem();
    }

    auto Font::GetSize() const -> core::f32 {
        return mPixelSize;
    }

    auto Font::GetLineHeight() const -> core::f32 {
        return mLineHeight;
    }

    auto Font::GetAscender() const -> core::f32 {
        return mAscender;
    }

    auto Font::GetKerning( core::u32 left, core::u32 right ) const -> core::f32 {
        const auto pair{ mKerning.find( core::u64{ left } << 32 | right ) };
        return pair == mKerning.end() ? 0.0f : pair->second;
    }

    auto Font::FindGlyph( core::u32 key ) const -> const FontGlyph * {
        const auto glyph{ mGlyphs.find( key ) };
        return glyph == mGlyphs.end() ? nullptr : &glyph->second;
    }

    auto Font::FindColorGlyph( eastl::span<const core::u32> sequence ) const -> const FontGlyph * {
        if ( sequence.empty() ) {
            return nullptr;
        }

        const eastl::string key{ reinterpret_cast<const char *>( sequence.data() ), sequence.size_bytes() };
        const auto found{ mColorGlyphs.find( key ) };
        return found != mColorGlyphs.end() && found->second != kMissingGlyph ? FindGlyph( found->second ) : nullptr;
    }

    auto Font::GetFallbackGlyph() const -> const FontGlyph * {
        for ( const auto key: { kReplacementCharacter, core::u32{ '?' }, kMissingGlyph } ) {
            if ( const auto *glyph{ FindGlyph( key ) } ) {
                return glyph;
            }
        }

        return nullptr;
    }

    auto Font::GetGlyphCount() const -> core::usize {
        return mGlyphs.size();
    }

    auto Font::GetPages() const -> eastl::span<const GlyphPage> {
        return { mPages.data(), mPages.size() };
    }
}// namespace mikoto::graphics
