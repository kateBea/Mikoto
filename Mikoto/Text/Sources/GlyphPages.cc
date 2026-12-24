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

#include <EASTL/algorithm.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <glm/glm.hpp>

#include <hb.h>

#include <slughorn/freetype.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Text/FontFace.hh>
#include <Text/GlyphPages.hh>
#include <Text/Utility.hh>

namespace mikoto::text {

    using namespace mikoto::core;

    static constexpr u32 kColorTexelBytes{ 4 };

    // Colour glyphs lie in rows, with an empty texel around each so they don't bleed into another.
    static constexpr u32 kColorPageWidth{ 2048 };
    static constexpr u32 kMaxPageSize{ 4096 };
    static constexpr u32 kColorPadding{ 1 };

    static constexpr f32 kMinColorSize{ 8.0f };
    static constexpr f32 kMaxColorSize{ 256.0f };

    // FreeType's 26.6 fixed point.
    static constexpr f32 kFixedPixel{ 64.0f };

    // The first character of a sequence asks for its plain form with this.
    static constexpr u32 kTextPresentation{ 0xFE0E };

    static auto CopyTexels( const slughorn::Atlas::TextureData &source, slughorn::Atlas::TextureData::Format format ) -> TexelData {
        if ( source.empty() ) {
            return {};
        }

        if ( source.format != format || source.depth || source.width > kMaxPageSize || source.height > kMaxPageSize ) {
            MKT_THROW_RUNTIME_ERROR( "SlugHorn made a texture the renderer has no format for." );
        }

        TexelData texels{ .mWidth = source.width, .mHeight = source.height };
        texels.mPixels.assign( source.bytes.data(), source.bytes.data() + source.bytes.size() );
        return texels;
    }

    // SlugHorn's bands leave out horizontal curves, which no ray of a fill crosses. Distances to the
    // edge need them too, so every curve is also kept in a list: ( p0, p1 ), ( p2, - ).
    static auto PackStrokeCurves( const eastl::vector<float4> &curves ) -> TexelData {
        if ( curves.empty() ) {
            return {};
        }

        TexelData texels{ .mWidth = slughorn::Atlas::DEFAULT_TEXTURE_WIDTH };
        texels.mHeight = ( static_cast<u32>( curves.size() ) + texels.mWidth - 1 ) / texels.mWidth;

        if ( texels.mHeight > kMaxPageSize ) {
            MKT_THROW_RUNTIME_ERROR( "A batch of glyphs has more curves than a texture holds." );
        }

        const auto *bytes{ reinterpret_cast<const ubyte *>( curves.data() ) };
        texels.mPixels.assign( bytes, bytes + curves.size() * sizeof( float4 ) );
        texels.mPixels.resize( usize{ texels.mWidth } * texels.mHeight * sizeof( float4 ), 0 );
        return texels;
    }

    static auto GetCurveBounds( const slughorn::Atlas::Curves &curves ) -> float4 {
        float2 lower{ curves.front().x1, curves.front().y1 };
        float2 upper{ lower };

        for ( const auto &curve: curves ) {
            for ( const float2 point: { float2{ curve.x1, curve.y1 }, float2{ curve.x2, curve.y2 }, float2{ curve.x3, curve.y3 } } ) {
                lower = glm::min( lower, point );
                upper = glm::max( upper, point );
            }
        }

        return { lower, upper };
    }

    auto GenerateOutlineGlyphs( FontFace &face, eastl::span<const u32> codepoints ) -> GlyphPageData {
        MKT_BEGIN_PROFILER();

        GlyphPageData page{};

        if ( !face.HasOutlines() ) {
            return page;
        }

        auto *source{ face.GetFace() };
        const auto scale{ slughorn::slug_t{ 1 } / static_cast<slughorn::slug_t>( source->units_per_EM ) };
        slughorn::Atlas atlas{};

        for ( const auto codepoint: codepoints ) {
            const auto index{ codepoint == renderer::kMissingGlyph ? 0u : face.GetGlyphIndex( codepoint ) };

            if ( ( index == 0 && codepoint != renderer::kMissingGlyph ) || FT_Load_Glyph( source, index, FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP ) != 0 ) {
                continue;
            }

            auto &glyph{ page.mGlyphs.emplace_back() };
            glyph.mKey = codepoint;
            glyph.mAdvance = static_cast<f32>( source->glyph->metrics.horiAdvance ) / static_cast<f32>( source->units_per_EM );

            // A space has no curves.
            slughorn::Atlas::ShapeInfo shape{};

            if ( slughorn::freetype::decomposeGlyph( source, scale, glyph.mAdvance, nullptr, shape ) ) {
                atlas.addShape( codepoint, shape );
            }
        }

        atlas.build();

        using Format = slughorn::Atlas::TextureData::Format;
        page.mCurves = CopyTexels( atlas.getCurveTextureData(), Format::RGBA32F );
        page.mBands = CopyTexels( atlas.getBandTextureData(), Format::RG16UI );

        eastl::vector<float4> strokeCurves{};

        for ( auto &glyph: page.mGlyphs ) {
            const auto shape{ atlas.getShape( glyph.mKey ) };

            if ( !shape || shape->curves.empty() ) {
                continue;
            }

            glyph.mBounds = GetCurveBounds( shape->curves );
            glyph.mBandTransform = { shape->bandScaleX, shape->bandScaleY, shape->bandOffsetX, shape->bandOffsetY };
            glyph.mBands = { shape->bandTexX, shape->bandTexY, shape->bandMaxX, shape->bandMaxY };
            glyph.mStrokeStart = static_cast<u32>( strokeCurves.size() );
            glyph.mStrokeCount = static_cast<u32>( shape->curves.size() );

            for ( const auto &curve: shape->curves ) {
                strokeCurves.push_back( { curve.x1, curve.y1, curve.x2, curve.y2 } );
                strokeCurves.push_back( { curve.x3, curve.y3, 0.0f, 0.0f } );
            }
        }

        page.mStrokeCurves = PackStrokeCurves( strokeCurves );
        return page;
    }

    // Outlined colour fonts take any size; bitmap ones have a few, of which the nearest is chosen.
    static auto SelectSize( FT_Face face, f32 pixelSize ) -> bool {
        if ( FT_Set_Pixel_Sizes( face, 0, static_cast<FT_UInt>( eastl::clamp( pixelSize, kMinColorSize, kMaxColorSize ) ) ) == 0 ) {
            return true;
        }

        i32 selected{};

        for ( i32 index{ 1 }; index < face->num_fixed_sizes; ++index ) {
            const auto distance{ [&]( i32 size ) {
                return glm::abs( static_cast<f32>( face->available_sizes[size].y_ppem ) / kFixedPixel - pixelSize );
            } };

            selected = distance( index ) < distance( selected ) ? index : selected;
        }

        return face->num_fixed_sizes > 0 && FT_Select_Size( face, selected ) == 0;
    }

    // The one glyph a sequence joins into, 0 when it stays several.
    static auto ShapeSequence( const FontFace &face, const eastl::vector<u32> &sequence ) -> u32 {
        auto *buffer{ face.GetShapingBuffer() };
        const auto length{ static_cast<i32>( sequence.size() ) };
        hb_buffer_reset( buffer );
        hb_buffer_set_flags( buffer, HB_BUFFER_FLAG_REMOVE_DEFAULT_IGNORABLES );
        hb_buffer_add_utf32( buffer, sequence.data(), length, 0, length );
        hb_buffer_guess_segment_properties( buffer );
        hb_shape( face.GetShapingFont(), buffer, nullptr, 0 );

        u32 count{};
        const auto *glyphs{ hb_buffer_get_glyph_infos( buffer, &count ) };
        return count == 1 ? glyphs[0].codepoint : 0;
    }

    // FreeType gives BGRA from the top row down ( or up, with a negative pitch ); pages are RGBA from the bottom up.
    static auto CopyColorBitmap( const FT_Bitmap &bitmap, TexelData &page, u32 x, u32 y ) -> void {
        for ( u32 row{}; row < bitmap.rows; ++row ) {
            const auto sourceRow{ bitmap.pitch >= 0 ? row : bitmap.rows - 1 - row };
            const auto *source{ bitmap.buffer + usize{ sourceRow } * static_cast<u32>( glm::abs( bitmap.pitch ) ) };
            auto *target{ page.mPixels.data() + ( usize{ y + bitmap.rows - 1 - row } * page.mWidth + x ) * kColorTexelBytes };

            for ( u32 column{}; column < bitmap.width; ++column ) {
                target[0] = source[2];
                target[1] = source[1];
                target[2] = source[0];
                target[3] = source[3];
                source += kColorTexelBytes;
                target += kColorTexelBytes;
            }
        }
    }

    auto GenerateColorGlyphs( FontFace &face, f32 pixelSize, eastl::span<const ColorGlyphRequest> requests ) -> GlyphPageData {
        MKT_BEGIN_PROFILER();

        GlyphPageData page{};
        auto *source{ face.GetFace() };

        if ( !face.HasColorGlyphs() || !SelectSize( source, pixelSize ) || source->size->metrics.y_ppem == 0 ) {
            return page;
        }

        const auto em{ static_cast<f32>( source->size->metrics.y_ppem ) };
        auto &texels{ page.mColor };
        texels.mWidth = kColorPageWidth;

        u32 x{ kColorPadding };
        u32 y{ kColorPadding };
        u32 rowHeight{};

        for ( const auto &request: requests ) {
            const auto &sequence{ request.mSequence };

            if ( sequence.empty() || sequence.size() > kMaxEmojiSequence || eastl::find( sequence.begin(), sequence.end(), kTextPresentation ) != sequence.end() ) {
                continue;
            }

            const auto index{ ShapeSequence( face, sequence ) };

            if ( index == 0 || FT_Load_Glyph( source, index, FT_LOAD_COLOR | FT_LOAD_RENDER ) != 0 ) {
                continue;
            }

            const auto &slot{ *source->glyph };
            const auto &bitmap{ slot.bitmap };

            if ( bitmap.pixel_mode != FT_PIXEL_MODE_BGRA || bitmap.width == 0 || bitmap.rows == 0 || bitmap.width + 2 * kColorPadding > texels.mWidth ) {
                continue;
            }

            if ( x + bitmap.width + kColorPadding > texels.mWidth ) {
                x = kColorPadding;
                y += rowHeight + 2 * kColorPadding;
                rowHeight = 0;
            }

            if ( y + bitmap.rows + kColorPadding > kMaxPageSize ) {
                break;
            }

            rowHeight = eastl::max( rowHeight, static_cast<u32>( bitmap.rows ) );
            texels.mHeight = y + rowHeight + kColorPadding;
            texels.mPixels.resize( usize{ texels.mWidth } * texels.mHeight * kColorTexelBytes, 0 );
            CopyColorBitmap( bitmap, texels, x, y );

            const float2 lower{ static_cast<f32>( slot.bitmap_left ), static_cast<f32>( slot.bitmap_top ) - static_cast<f32>( bitmap.rows ) };
            const float2 size{ bitmap.width, bitmap.rows };
            const float2 corner{ x, y };

            auto &glyph{ page.mGlyphs.emplace_back() };
            glyph.mKey = request.mGlyphKey;
            glyph.mImageType = renderer::GlyphImageType::eColor;
            glyph.mAdvance = static_cast<f32>( slot.advance.x ) / ( kFixedPixel * em );
            glyph.mBounds = { lower / em, ( lower + size ) / em };
            glyph.mImageBounds = { corner, corner + size };
            x += bitmap.width + 2 * kColorPadding;
        }

        // The page's height is known only now.
        const float2 extent{ texels.mWidth, texels.mHeight };

        for ( auto &glyph: page.mGlyphs ) {
            glyph.mImageBounds /= float4{ extent, extent };
        }

        return page;
    }

    auto DrawFontSample( FontFace &face, eastl::string_view text, u32 pixelSize ) -> TexelData {
        MKT_BEGIN_PROFILER();

        TexelData texels{ .mWidth = pixelSize * 2, .mHeight = pixelSize * 2 };
        texels.mPixels.resize( usize{ texels.mWidth } * texels.mHeight * kColorTexelBytes, 0 );

        for ( usize alpha{ kColorTexelBytes - 1 }; alpha < texels.mPixels.size(); alpha += kColorTexelBytes ) {
            texels.mPixels[alpha] = 0xFF;
        }

        auto *source{ face.GetFace() };

        if ( !SelectSize( source, static_cast<f32>( pixelSize ) ) ) {
            return texels;
        }

        const auto advanceOf{ [&]( char character ) -> i32 {
            return FT_Load_Char( source, static_cast<FT_ULong>( character ), FT_LOAD_DEFAULT ) == 0 ? static_cast<i32>( static_cast<f32>( source->glyph->advance.x ) / kFixedPixel ) : 0;
        } };

        i32 width{};

        for ( const auto character: text ) {
            width += advanceOf( character );
        }

        // Centred, with the baseline where capitals leave as much room above as below.
        auto pen{ ( static_cast<i32>( texels.mWidth ) - width ) / 2 };
        const auto baseline{ static_cast<i32>( texels.mHeight * 2 / 3 ) };

        for ( const auto character: text ) {
            if ( FT_Load_Char( source, static_cast<FT_ULong>( character ), FT_LOAD_RENDER ) != 0 || source->glyph->bitmap.pixel_mode != FT_PIXEL_MODE_GRAY ) {
                continue;
            }

            const auto &bitmap{ source->glyph->bitmap };

            for ( u32 row{}; row < bitmap.rows; ++row ) {
                for ( u32 column{}; column < bitmap.width; ++column ) {
                    const auto x{ pen + source->glyph->bitmap_left + static_cast<i32>( column ) };
                    const auto y{ baseline - source->glyph->bitmap_top + static_cast<i32>( row ) };

                    if ( x < 0 || y < 0 || x >= static_cast<i32>( texels.mWidth ) || y >= static_cast<i32>( texels.mHeight ) ) {
                        continue;
                    }

                    const auto coverage{ bitmap.buffer[usize{ row } * static_cast<u32>( bitmap.pitch ) + column] };
                    auto *target{ texels.mPixels.data() + ( static_cast<usize>( y ) * texels.mWidth + static_cast<usize>( x ) ) * kColorTexelBytes };
                    eastl::fill_n( target, kColorTexelBytes - 1, eastl::max( target[0], coverage ) );
                }
            }

            pen += static_cast<i32>( static_cast<f32>( source->glyph->advance.x ) / kFixedPixel );
        }

        return texels;
    }
}// namespace mikoto::text
