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

#include <filesystem>
#include <fstream>

#include <EASTL/array.h>
#include <EASTL/string_view.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H

#include <hb.h>
#include <hb-ot.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Text/FontFace.hh>

namespace mikoto::text {

    static constexpr FT_ULong kWeightAxis{ FT_MAKE_TAG( 'w', 'g', 'h', 't' ) };

    // FreeType's 16.16 fixed point.
    static constexpr core::f32 kFixedOne{ 65536.0f };

    static auto ReadFile( const char *path ) -> eastl::vector<core::ubyte> {
        std::error_code error{};
        const std::filesystem::path file{ reinterpret_cast<const char8_t *>( path ) };
        const auto size{ std::filesystem::file_size( file, error ) };
        std::ifstream stream{ file, std::ios::binary };

        if ( error || size == 0 || !stream ) {
            return {};
        }

        eastl::vector<core::ubyte> bytes( static_cast<core::usize>( size ) );
        stream.read( reinterpret_cast<char *>( bytes.data() ), static_cast<std::streamsize>( bytes.size() ) );
        return stream ? eastl::move( bytes ) : eastl::vector<core::ubyte>{};
    }

    FontFace::FontFace( const char *path, core::f32 weight )
        : mFile{ ReadFile( path ) } {
        MKT_BEGIN_PROFILER();
        Open( mFile, 0, path );

        if ( weight > 0.0f ) {
            SetWeight( weight );
        }
    }

    FontFace::FontFace( eastl::span<const core::ubyte> file, core::u32 faceIndex ) {
        MKT_BEGIN_PROFILER();
        Open( file, faceIndex, "The font in memory" );
    }

    auto FontFace::Open( eastl::span<const core::ubyte> file, core::u32 faceIndex, const char *name ) -> void {
        if ( file.empty() || FT_Init_FreeType( &mLibrary ) != 0 ||
             FT_New_Memory_Face( mLibrary, file.data(), static_cast<FT_Long>( file.size() ), static_cast<FT_Long>( faceIndex ), &mFace ) != 0 ) {
            Close();
            MKT_THROW_RUNTIME_ERROR( string::Format( "{} is not a font.", name ) );
        }

        auto *blob{ hb_blob_create( reinterpret_cast<const char *>( file.data() ), static_cast<core::u32>( file.size() ), HB_MEMORY_MODE_READONLY, nullptr, nullptr ) };
        auto *face{ hb_face_create( blob, faceIndex ) };
        mShapingFont = hb_font_create( face );
        mShapingBuffer = hb_buffer_create();
        hb_ot_font_set_funcs( mShapingFont );

        // The font keeps what it needs of both.
        hb_face_destroy( face );
        hb_blob_destroy( blob );

        if ( mFace->units_per_EM > 0 ) {
            const auto unitsPerEm{ static_cast<core::f32>( mFace->units_per_EM ) };
            mMetrics.mLineHeight = static_cast<core::f32>( mFace->height ) / unitsPerEm;
            mMetrics.mAscender = static_cast<core::f32>( mFace->ascender ) / unitsPerEm;
            mMetrics.mDescender = static_cast<core::f32>( mFace->descender ) / unitsPerEm;
        }
    }

    auto FontFace::SetWeight( core::f32 weight ) -> void {
        FT_MM_Var *axes{};

        if ( FT_Get_MM_Var( mFace, &axes ) != 0 ) {
            return;
        }

        // Every axis keeps its default but the weight, which stays in the range the font has.
        eastl::vector<FT_Fixed> coordinates( axes->num_axis );

        for ( FT_UInt axis{}; axis < axes->num_axis; ++axis ) {
            const auto &source{ axes->axis[axis] };
            coordinates[axis] = source.def;

            if ( source.tag == kWeightAxis ) {
                coordinates[axis] = eastl::clamp( static_cast<FT_Fixed>( weight * kFixedOne ), source.minimum, source.maximum );

                const hb_variation_t variation{ .tag = HB_TAG( 'w', 'g', 'h', 't' ), .value = static_cast<core::f32>( coordinates[axis] ) / kFixedOne };
                hb_font_set_variations( mShapingFont, &variation, 1 );
            }
        }

        FT_Set_Var_Design_Coordinates( mFace, axes->num_axis, coordinates.data() );
        FT_Done_MM_Var( mLibrary, axes );
    }

    auto FontFace::GetKerning( core::u32 left, core::u32 right ) const -> core::f32 {
        // Ligatures would join the pair and leave nothing to measure.
        static constexpr eastl::array kFeatures{
            hb_feature_t{ HB_TAG( 'l', 'i', 'g', 'a' ), 0, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END },
            hb_feature_t{ HB_TAG( 'c', 'l', 'i', 'g' ), 0, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END },
            hb_feature_t{ HB_TAG( 'c', 'a', 'l', 't' ), 0, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END },
        };

        const eastl::array pair{ left, right };
        hb_buffer_reset( mShapingBuffer );
        hb_buffer_add_utf32( mShapingBuffer, pair.data(), static_cast<core::i32>( pair.size() ), 0, static_cast<core::i32>( pair.size() ) );
        hb_buffer_guess_segment_properties( mShapingBuffer );
        hb_buffer_set_direction( mShapingBuffer, HB_DIRECTION_LTR );
        hb_shape( mShapingFont, mShapingBuffer, kFeatures.data(), static_cast<core::u32>( kFeatures.size() ) );

        core::u32 count{};
        const auto *glyphs{ hb_buffer_get_glyph_infos( mShapingBuffer, &count ) };
        const auto *positions{ hb_buffer_get_glyph_positions( mShapingBuffer, &count ) };

        if ( count != pair.size() || mFace->units_per_EM == 0 ) {
            return 0.0f;
        }

        const auto advance{ hb_font_get_glyph_h_advance( mShapingFont, glyphs[0].codepoint ) };
        return static_cast<core::f32>( positions[0].x_advance - advance ) / static_cast<core::f32>( mFace->units_per_EM );
    }

    auto FontFace::GetGlyphIndex( core::u32 codepoint ) const -> core::u32 {
        return FT_Get_Char_Index( mFace, codepoint );
    }

    auto FontFace::GetGlyphBox( core::u32 codepoint ) const -> eastl::optional<GlyphBox> {
        const auto glyph{ GetGlyphIndex( codepoint ) };

        if ( glyph == 0 || !HasOutlines() || FT_Load_Glyph( mFace, glyph, FT_LOAD_NO_SCALE ) != 0 ) {
            return {};
        }

        const auto unitsPerEm{ static_cast<core::f32>( mFace->units_per_EM ) };
        const auto &metrics{ mFace->glyph->metrics };
        const auto left{ metrics.horiBearingX };
        const auto top{ metrics.horiBearingY };
        return GlyphBox{
            .mAdvance = static_cast<core::f32>( metrics.horiAdvance ) / unitsPerEm,
            .mBounds = core::float4{ left, top - metrics.height, left + metrics.width, top } / unitsPerEm,
        };
    }

    auto FontFace::GetMetrics() const -> const FontMetrics & {
        return mMetrics;
    }

    auto FontFace::HasOutlines() const -> bool {
        return FT_IS_SCALABLE( mFace ) && mFace->units_per_EM > 0;
    }

    auto FontFace::HasColorGlyphs() const -> bool {
        return FT_HAS_COLOR( mFace );
    }

    auto FontFace::GetFace() const -> FT_FaceRec_ * {
        return mFace;
    }

    auto FontFace::GetShapingFont() const -> hb_font_t * {
        return mShapingFont;
    }

    auto FontFace::GetShapingBuffer() const -> hb_buffer_t * {
        return mShapingBuffer;
    }

    auto FontFace::Close() -> void {
        if ( mShapingBuffer ) {
            hb_buffer_destroy( mShapingBuffer );
        }

        if ( mShapingFont ) {
            hb_font_destroy( mShapingFont );
        }

        if ( mFace ) {
            FT_Done_Face( mFace );
        }

        if ( mLibrary ) {
            FT_Done_FreeType( mLibrary );
        }
    }

    FontFace::~FontFace() {
        Close();
    }
}// namespace mikoto::text
