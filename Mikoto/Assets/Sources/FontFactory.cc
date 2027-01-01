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
#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/sort.h>
#include <EASTL/vector.h>

#include <Assets/FontFactory.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/File.hh>
#include <Filesystem/SavedPath.hh>

#include <Logging/Logger.hh>

#include <Text/FontFace.hh>
#include <Text/Utility.hh>

namespace mikoto::asset {

    using namespace mikoto::core;
    using namespace mikoto::graphics;

    static constexpr const char *kFontAssetExtension{ "mktfont" };
    static constexpr const char *kDefaultColorFont{ "Resources/Fonts/Emoji/NotoColorEmoji.ttf" };
    static constexpr const char *kDefaultFallback{ "Resources/Fonts/Noto_Sans_JP/static/NotoSansJP-Regular.ttf" };
    static constexpr const char *kSampleText{ "Aa" };

    // Every font starts with the printable ones of ASCII.
    static constexpr u32 kFirstPrintable{ 0x20 };
    static constexpr u32 kLastPrintable{ 0x7E };
    static constexpr u32 kLastCharacter{ 0x10FFFF };
    static constexpr u32 kReplacementCharacter{ 0xFFFD };
    static constexpr u32 kTextPresentation{ 0xFE0E };

    // Glyphs are made in small batches with textures of their own, so those in use never change.
    static constexpr usize kOutlineBatch{ 256 };
    static constexpr usize kColorBatch{ 64 };

    struct FontAsset {
        filesystem::Path mFile{};
        f32 mWeight{};
        eastl::vector<filesystem::Path> mFallbacks{};
    };

    static auto ReadFontAsset( const filesystem::Path &path ) -> FontAsset {
        if ( !path.IsExtension( kFontAssetExtension ) ) {
            return { .mFile = path, .mFallbacks = { filesystem::Path{ kDefaultFallback } } };
        }

        const filesystem::File file{ path };
        const auto root = core::YamlParser::Parse( file.GetContentsString() );
        const auto resolve{ [folder = path.GetDirectory().GetPathTyped<std::filesystem::path>()]( const yaml::Node &node ) {
            return filesystem::Path{ filesystem::ResolveSavedPath( node.as<std::string>(), folder ) };
        } };

        FontAsset asset{ .mFile = resolve( root["Font"] ), .mWeight = root["Weight"].as<f32>( 0.0f ) };

        if ( const auto fallbacks = root["Fallback"]; fallbacks && fallbacks.IsSequence() ) {
            for ( const auto &fallback: fallbacks ) {
                asset.mFallbacks.push_back( resolve( fallback ) );
            }
        }
        else {
            asset.mFallbacks.push_back( filesystem::Path{ kDefaultFallback } );
        }

        return asset;
    }

    // Line breaks and control characters have no glyph.
    static auto IsVisible( u32 codepoint ) -> bool {
        return codepoint >= kFirstPrintable && codepoint <= kLastCharacter && !text::IsLineBreak( codepoint );
    }

    static auto GetSequenceKey( eastl::span<const u32> sequence ) -> eastl::string {
        return { reinterpret_cast<const char *>( sequence.data() ), sequence.size_bytes() };
    }

    FontFactory::FontFactory( const FontFactoryCreateInfo &options )
        : mDevice{ options.mDevice } {
    }

    auto FontFactory::Initialize() -> void {
        mIsInitialized = true;
    }

    auto FontFactory::Shutdown() -> void {
        mFallbackFonts.clear();
        mUploads.reset();
        mIsInitialized = false;
    }

    auto FontFactory::LoadFont( const FontLoadDescription &description ) -> FontHandle {
        MKT_BEGIN_PROFILER();

        if ( description.mFile.IsEmpty() ) {
            return {};
        }

        const std::lock_guard lock{ mMutex };
        const auto path{ description.mFile->GetPath() };

        try {
            auto font{ OpenFont( path, description.mSize ) };

            if ( !description.mColorFont.IsEmpty() ) {
                font->mColorFontPath = description.mColorFont;
            }

            return font;
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Font load failed for {}: {}", path.GetC_Str(), error.what() );
            return {};
        }
    }

    auto FontFactory::OpenFont( const filesystem::Path &path, f32 pixelSize ) -> FontHandle {
        auto asset{ ReadFontAsset( path ) };
        auto font{ FontHandle::New( path, pixelSize ) };
        font->mFile = asset.mFile;
        font->mWeight = asset.mWeight;
        font->mFallbackPaths = eastl::move( asset.mFallbacks );
        font->mFace = eastl::make_shared<text::FontFace>( asset.mFile.GetC_Str(), asset.mWeight );
        font->mLineHeight = font->mFace->GetMetrics().mLineHeight;
        font->mAscender = font->mFace->GetMetrics().mAscender;

        // An emoji font draws its own.
        font->mColorFontPath = font->mFace->HasColorGlyphs() ? asset.mFile : filesystem::Path{ kDefaultColorFont };

        eastl::vector<u32> characters{ kMissingGlyph, kReplacementCharacter };

        for ( auto codepoint{ kFirstPrintable }; codepoint <= kLastPrintable; ++codepoint ) {
            characters.push_back( codepoint );
        }

        font->mRequested.insert( characters.begin(), characters.end() );
        AddPage( *font, text::GenerateOutlineGlyphs( *font->mFace, characters ) );
        return font;
    }

    auto FontFactory::GetFallbackFont( const filesystem::Path &path ) -> FontHandle {
        const auto [entry, isNew]{ mFallbackFonts.try_emplace( path.GetAbsolute() ) };

        if ( !isNew ) {
            return entry->second;
        }

        try {
            auto font{ OpenFont( path, FontLoadDescription{}.mSize ) };

            // Characters it lacks are for the next font in the list of the one that asked.
            font->mFallbackPaths.clear();
            entry->second = eastl::move( font );
        } catch ( const std::exception &error ) {
            // Kept as null, so it isn't tried for every character.
            MKT_CORE_LOGGER_WARN( "The fallback font {} could not be loaded: {}", path.GetC_Str(), error.what() );
        }

        return entry->second;
    }

    auto FontFactory::EnsureGlyphs( graphics::Font &font, eastl::span<const u32> codepoints ) -> void {
        MKT_BEGIN_PROFILER();

        const std::lock_guard lock{ mMutex };

        try {
            AddColorGlyphs( font, codepoints );
            AddOutlines( font, codepoints );
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Glyphs of {} could not be made: {}", font.GetPath().GetC_Str(), error.what() );
        }

        // Of the font's own characters only: two fonts have no common spacing.
        for ( usize index{ 1 }; index < codepoints.size(); ++index ) {
            const auto left{ codepoints[index - 1] };
            const auto right{ codepoints[index] };

            if ( !IsVisible( left ) || !IsVisible( right ) ) {
                continue;
            }

            if ( const auto [pair, isNew]{ font.mKerning.try_emplace( u64{ left } << 32 | right ) }; isNew && font.mFace->GetGlyphIndex( left ) != 0 && font.mFace->GetGlyphIndex( right ) != 0 ) {
                pair->second = font.mFace->GetKerning( left, right );
            }
        }
    }

    auto FontFactory::AddOutlines( graphics::Font &font, eastl::span<const u32> codepoints ) -> void {
        eastl::vector<u32> own{};
        eastl::vector<u32> foreign{};

        for ( const auto codepoint: codepoints ) {
            // Remembered even when no font has it, or it would be looked for every frame.
            if ( IsVisible( codepoint ) && font.mRequested.insert( codepoint ).second ) {
                ( font.mFace->GetGlyphIndex( codepoint ) != 0 ? own : foreign ).push_back( codepoint );
            }
        }

        for ( usize start{}; start < own.size(); start += kOutlineBatch ) {
            const auto batch{ eastl::span<const u32>{ own }.subspan( start, eastl::min( kOutlineBatch, own.size() - start ) ) };
            AddPage( font, text::GenerateOutlineGlyphs( *font.mFace, batch ) );
        }

        if ( !foreign.empty() ) {
            AddFallbacks( font, foreign );
        }
    }

    auto FontFactory::AddFallbacks( graphics::Font &font, eastl::span<const u32> codepoints ) -> void {
        for ( const auto &path: font.mFallbackPaths ) {
            auto fallback{ GetFallbackFont( path ) };

            if ( !fallback ) {
                continue;
            }

            AddOutlines( *fallback, codepoints );

            for ( const auto codepoint: codepoints ) {
                const auto *source{ fallback->FindGlyph( codepoint ) };

                if ( !source || font.mGlyphs.contains( codepoint ) ) {
                    continue;
                }

                // The glyph keeps its textures; its page joins this font's.
                const auto &page{ fallback->mPages[source->mPage] };
                const auto known{ eastl::find_if( font.mPages.begin(), font.mPages.end(), [&page]( const GlyphPage &candidate ) {
                    return candidate.mCurves == page.mCurves && candidate.mStrokeCurves == page.mStrokeCurves;
                } ) };

                auto glyph{ *source };
                glyph.mPage = static_cast<u32>( known - font.mPages.begin() );

                if ( known == font.mPages.end() ) {
                    font.mPages.push_back( page );
                }

                font.mGlyphs.emplace( codepoint, glyph );
            }
        }
    }

    auto FontFactory::AddColorGlyphs( graphics::Font &font, eastl::span<const u32> codepoints ) -> void {
        eastl::vector<text::ColorGlyphRequest> missing{};
        const auto request{ [&]( eastl::span<const u32> sequence ) {
            // Until it is drawn, and for good if the font can't draw it, the sequence has no glyph.
            if ( font.mColorGlyphs.try_emplace( GetSequenceKey( sequence ), kMissingGlyph ).second ) {
                missing.push_back( { .mGlyphKey = font.mNextColorGlyph++, .mSequence = { sequence.begin(), sequence.end() } } );
            }
        } };

        for ( usize index{}; index < codepoints.size(); ++index ) {
            const auto length{ text::EmojiSequenceLength( { codepoints.data() + index, codepoints.size() - index } ) };

            if ( length == 0 ) {
                continue;
            }

            const auto sequence{ codepoints.subspan( index, length ) };
            request( sequence );

            // One the font can't join still shows its first emoji.
            if ( length > 1 && sequence[1] != kTextPresentation ) {
                request( sequence.first( 1 ) );
            }
        }

        if ( missing.empty() ) {
            return;
        }

        if ( !font.mColorFace ) {
            font.mColorFace = eastl::make_shared<text::FontFace>( font.mColorFontPath.GetC_Str() );
        }

        for ( usize start{}; start < missing.size(); start += kColorBatch ) {
            const eastl::span<const text::ColorGlyphRequest> batch{ missing.data() + start, eastl::min( kColorBatch, missing.size() - start ) };
            AddPage( font, text::GenerateColorGlyphs( *font.mColorFace, font.mPixelSize, batch ) );
        }

        for ( const auto &glyph: missing ) {
            if ( font.mGlyphs.contains( glyph.mGlyphKey ) ) {
                font.mColorGlyphs[GetSequenceKey( glyph.mSequence )] = glyph.mGlyphKey;
            }
        }
    }

    auto FontFactory::AddPage( graphics::Font &font, const text::GlyphPageData &page ) -> void {
        if ( page.mGlyphs.empty() ) {
            return;
        }

        const auto index{ static_cast<u32>( font.mPages.size() ) };
        auto &uploads{ GetUploads() };
        font.mPages.push_back( GlyphPage{
            .mCurves = UploadTexels( *mDevice, uploads, page.mCurves, rhi::Format::eRGBA32_FLOAT ),
            .mBands = UploadTexels( *mDevice, uploads, page.mBands, rhi::Format::eRG16_UINT ),
            .mStrokeCurves = UploadTexels( *mDevice, uploads, page.mStrokeCurves, rhi::Format::eRGBA32_FLOAT ),
            .mColor = UploadTexels( *mDevice, uploads, page.mColor, rhi::Format::eRGBA8_UNORM ),
        } );
        uploads.Submit();

        for ( auto glyph: page.mGlyphs ) {
            glyph.mPage = index;
            font.mGlyphs.emplace( glyph.mKey, glyph );
        }
    }

    auto FontFactory::GetUploads() -> TextureUploader & {
        if ( !mUploads ) {
            mUploads = eastl::make_unique<TextureUploader>( *mDevice );
        }

        return *mUploads;
    }

    auto FontFactory::UploadTexels( rhi::IGpuDevice &device, TextureUploader &uploads, const text::TexelData &texels, rhi::Format format ) -> rhi::TextureHandle {
        if ( texels.mPixels.empty() ) {
            return {};
        }

        const auto texture{ device.CreateTexture( rhi::TextureCreateDescription{}
            .SetWidth( texels.mWidth )
            .SetHeight( texels.mHeight )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetMultisampling( rhi::Multisampling::eMsaaX1 )
            .SetFormat( format )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) ) };

        if ( !texture ) {
            MKT_THROW_RUNTIME_ERROR( "A glyph texture could not be created." );
        }

        uploads.Write( texture, texels.mPixels.data(), texels.mPixels.size() );

        return texture;
    }

    auto FontFactory::GetOutline( graphics::Font &font, u32 codepoint ) -> text::GlyphOutline {
        const std::lock_guard lock{ mMutex };

        if ( font.mFace->GetGlyphIndex( codepoint ) != 0 || codepoint == kMissingGlyph ) {
            return text::ReadGlyphOutline( *font.mFace, codepoint );
        }

        for ( const auto &path: font.mFallbackPaths ) {
            if ( const auto fallback{ GetFallbackFont( path ) }; fallback && fallback->mFace->GetGlyphIndex( codepoint ) != 0 ) {
                return text::ReadGlyphOutline( *fallback->mFace, codepoint );
            }
        }

        return {};
    }

    auto FontFactory::DrawSample( graphics::Font &font, u32 pixelSize ) -> rhi::TextureHandle {
        const std::lock_guard lock{ mMutex };

        // Drawing sets a size on the face, which the outlines don't use.
        auto &uploads{ GetUploads() };
        auto sample{ UploadTexels( *mDevice, uploads, text::DrawFontSample( *font.mFace, kSampleText, pixelSize ), rhi::Format::eRGBA8_UNORM ) };
        uploads.Submit();

        return sample;
    }
}// namespace mikoto::asset
