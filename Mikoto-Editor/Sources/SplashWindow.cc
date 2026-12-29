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

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

#include <EASTL/sort.h>

#include <SDL3/SDL.h>

#include <stb_image.h>

// stb_truetype's functions stay private to this file; ImGui keeps its own copy the same way.
// https://github.com/nothings/stb/blob/master/stb_truetype.h
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb_truetype.h>

#include <Application/SplashWindow.hh>
#include <Core/WorkStatus.hh>
#include <Logging/Logger.hh>

namespace mikoto::editor {

    // The layout in window points; the images are twice this size.
    static constexpr core::i32 kPanelWidth{ 290 };
    static constexpr core::i32 kPictureWidth{ 430 };
    static constexpr core::i32 kWidth{ kPanelWidth + kPictureWidth };
    static constexpr core::i32 kHeight{ 460 };
    static constexpr core::f32 kMargin{ 36.0f };
    static constexpr core::f32 kTextHeight{ 12.0f };
    static constexpr core::f32 kVersionY{ 370.0f };
    static constexpr core::f32 kStepY{ 394.0f };
    static constexpr core::f32 kBarY{ 422.0f };
    static constexpr core::f32 kPanelBarWidth{ 248.0f };
    static constexpr core::f32 kBarHeight{ 3.0f };
    static constexpr core::f32 kFailureY{ 236.0f };
    static constexpr core::f32 kLineSpacing{ 1.45f };

    // Colours as 0xRRGGBB: the panel ( the background image's ), the editor's text, muted text,
    // the logo's red and the bar's track.
    static constexpr core::u32 kBackgroundColor{ 0x202022 };
    static constexpr core::u32 kTextColor{ 0xE8E6E2 };
    static constexpr core::u32 kMutedColor{ 0x96969C };
    static constexpr core::u32 kAccentColor{ 0xEC4834 };
    static constexpr core::u32 kTrackColor{ 0x3C3C40 };
    static constexpr core::u32 kFailureColor{ 0xF06E60 };

    // Pictures: how long each stays, how long one takes to come in, and how wide the panel fades into them.
    static constexpr core::u64 kPictureMilliseconds{ 3000 };
    static constexpr core::u64 kPictureFadeMilliseconds{ 500 };
    static constexpr core::f32 kPanelFadeWidth{ 110.0f };

    static constexpr Uint32 kFailureWaitMilliseconds{ 100 };

    static auto ReadFile( const filesystem::Path &path ) -> eastl::vector<core::u8> {
        std::ifstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::ate };

        if ( !stream ) {
            return {};
        }

        eastl::vector<core::u8> bytes( static_cast<core::usize>( stream.tellg() ) );
        stream.seekg( 0 );
        stream.read( reinterpret_cast<char *>( bytes.data() ), static_cast<std::streamsize>( bytes.size() ) );
        return bytes;
    }

    // The next code point of UTF-8 text; malformed bytes read as U+FFFD.
    static auto NextCodePoint( eastl::string_view text, core::usize &index ) -> core::i32 {
        static constexpr core::i32 kReplacement{ 0xFFFD };
        const auto lead{ static_cast<core::u8>( text[index++] ) };
        const core::usize extra{ lead < 0x80 ? 0u : lead >= 0xF0 ? 3u : lead >= 0xE0 ? 2u : lead >= 0xC0 ? 1u : 4u };

        if ( extra == 4 || index + extra > text.size() ) {
            return kReplacement;
        }

        core::i32 codePoint{ extra == 0 ? lead : lead & ( 0x3F >> extra ) };

        for ( core::usize byte{}; byte < extra; ++byte ) {
            codePoint = ( codePoint << 6 ) | ( static_cast<core::u8>( text[index++] ) & 0x3F );
        }

        return codePoint;
    }

    static auto SetDrawColor( SDL_Renderer *renderer, core::u32 color ) -> void {
        SDL_SetRenderDrawColor( renderer, ( color >> 16 ) & 0xFF, ( color >> 8 ) & 0xFF, color & 0xFF, SDL_ALPHA_OPAQUE );
    }

    static auto GetFloatColor( core::u32 color, core::f32 alpha ) -> SDL_FColor {
        static constexpr core::f32 kMaximum{ 255.0f };
        return {
            static_cast<core::f32>( ( color >> 16 ) & 0xFF ) / kMaximum,
            static_cast<core::f32>( ( color >> 8 ) & 0xFF ) / kMaximum,
            static_cast<core::f32>( color & 0xFF ) / kMaximum,
            alpha,
        };
    }

    auto SplashWindow::Create( const SplashDescription &description ) -> eastl::unique_ptr<SplashWindow> {
        eastl::unique_ptr<SplashWindow> splash{ new SplashWindow{} };
        splash->FindPictures( description.mPictures );
        const bool hasPictures{ !splash->mPictures.empty() };
        splash->mBarWidth = hasPictures ? kPanelBarWidth : kWidth - kMargin * 2.0f;

        // Borderless and centred like the main window; not in the taskbar's way for long.
        splash->mWindow = SDL_CreateWindow( "Mikoto", kWidth, kHeight, SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN );

        if ( !splash->mWindow || !( splash->mRenderer = SDL_CreateRenderer( splash->mWindow, nullptr ) ) ) {
            MKT_CORE_LOGGER_WARN( "The splash window cannot be shown: {}", SDL_GetError() );
            return nullptr;
        }

        SDL_SetWindowPosition( splash->mWindow, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED );
        splash->mDensity = std::max( 1.0f, SDL_GetWindowPixelDensity( splash->mWindow ) );

        splash->mPanel = splash->LoadTexture( hasPictures ? description.mPanel : description.mBanner );
        splash->ShowNextPicture();

        splash->mFontData = ReadFile( description.mFont );
        splash->mFont = eastl::make_unique<stbtt_fontinfo>();

        if ( splash->mFontData.empty() || !stbtt_InitFont( splash->mFont.get(), splash->mFontData.data(), stbtt_GetFontOffsetForIndex( splash->mFontData.data(), 0 ) ) ) {
            MKT_CORE_LOGGER_WARN( "The splash font '{}' cannot be read.", description.mFont.GetC_Str() );
            splash->mFont.reset();
        }

        splash->mVersion = splash->MakeText( description.mVersion, kMutedColor );
        SDL_ShowWindow( splash->mWindow );
        splash->Draw();
        return splash;
    }

    SplashWindow::~SplashWindow() {
        DestroyText( mVersion );
        DestroyText( mStep );

        for ( auto &line: mFailure ) {
            DestroyText( line );
        }

        for ( auto *texture: { mPanel, mPicture, mPreviousPicture } ) {
            if ( texture ) {
                SDL_DestroyTexture( texture );
            }
        }

        if ( mRenderer ) {
            SDL_DestroyRenderer( mRenderer );
        }

        if ( mWindow ) {
            SDL_DestroyWindow( mWindow );
        }
    }

    auto SplashWindow::LoadTexture( const filesystem::Path &path ) -> SDL_Texture * {
        const auto image{ ReadFile( path ) };
        int width{};
        int height{};
        int channels{};
        SDL_Texture *texture{};

        if ( auto *pixels{ image.empty() ? nullptr : stbi_load_from_memory( image.data(), static_cast<int>( image.size() ), &width, &height, &channels, STBI_rgb_alpha ) } ) {
            if ( auto *surface{ SDL_CreateSurfaceFrom( width, height, SDL_PIXELFORMAT_RGBA32, pixels, width * STBI_rgb_alpha ) } ) {
                texture = SDL_CreateTextureFromSurface( mRenderer, surface );
                SDL_DestroySurface( surface );
            }

            stbi_image_free( pixels );
        }

        if ( texture ) {
            SDL_SetTextureBlendMode( texture, SDL_BLENDMODE_BLEND );
        }
        else {
            MKT_CORE_LOGGER_WARN( "The splash image '{}' cannot be read.", path.GetC_Str() );
        }

        return texture;
    }

    auto SplashWindow::FindPictures( const filesystem::Path &folder ) -> void {
        std::error_code error{};

        for ( const auto &entry: std::filesystem::directory_iterator{ folder.GetPathTyped<std::filesystem::path>(), error } ) {
            const auto extension{ entry.path().extension() };

            if ( extension == ".jpg" || extension == ".jpeg" || extension == ".png" ) {
                mPictures.emplace_back( entry.path() );
            }
        }

        if ( mPictures.empty() ) {
            return;
        }

        eastl::sort( mPictures.begin(), mPictures.end(), []( const auto &left, const auto &right ) {
            return left.GetPath() < right.GetPath();
        } );

        const auto now{ std::chrono::system_clock::now().time_since_epoch() };
        mNextPicture = static_cast<core::usize>( std::chrono::duration_cast<std::chrono::seconds>( now ).count() ) % mPictures.size();
    }

    auto SplashWindow::ShowNextPicture() -> void {
        for ( core::usize attempt{}; attempt < mPictures.size(); ++attempt ) {
            auto *picture{ LoadTexture( mPictures[mNextPicture] ) };
            mNextPicture = ( mNextPicture + 1 ) % mPictures.size();

            if ( picture ) {
                if ( mPreviousPicture ) {
                    SDL_DestroyTexture( mPreviousPicture );
                }

                mPreviousPicture = mPicture;
                mPicture = picture;
                break;
            }
        }

        mPictureTime = SDL_GetTicks();
    }

    // One line of text at kTextHeight, rasterized at the display's pixel density.
    auto SplashWindow::MakeText( eastl::string_view text, core::u32 color ) -> Text {
        if ( !mFont || text.empty() ) {
            return {};
        }

        const core::f32 scale{ stbtt_ScaleForPixelHeight( mFont.get(), kTextHeight * mDensity ) };
        int ascent{};
        int descent{};
        int lineGap{};
        stbtt_GetFontVMetrics( mFont.get(), &ascent, &descent, &lineGap );

        const int baseline{ static_cast<int>( std::ceil( static_cast<core::f32>( ascent ) * scale ) ) };
        const int height{ baseline + static_cast<int>( std::ceil( static_cast<core::f32>( -descent ) * scale ) ) };

        // First the width, from advances and kerning.
        eastl::vector<core::i32> codePoints{};

        for ( core::usize index{}; index < text.size(); ) {
            codePoints.push_back( NextCodePoint( text, index ) );
        }

        core::f32 pen{};

        for ( core::usize glyph{}; glyph < codePoints.size(); ++glyph ) {
            int advance{};
            int bearing{};
            stbtt_GetCodepointHMetrics( mFont.get(), codePoints[glyph], &advance, &bearing );
            pen += static_cast<core::f32>( advance ) * scale;

            if ( glyph + 1 < codePoints.size() ) {
                pen += static_cast<core::f32>( stbtt_GetCodepointKernAdvance( mFont.get(), codePoints[glyph], codePoints[glyph + 1] ) ) * scale;
            }
        }

        const int width{ static_cast<int>( std::ceil( pen ) ) + 1 };
        eastl::vector<core::u8> coverage( static_cast<core::usize>( width * height ), 0 );
        eastl::vector<core::u8> glyphCoverage{};
        pen = 0.0f;

        // Each glyph renders on its own and merges by maximum: neighbours may overlap.
        for ( core::usize glyph{}; glyph < codePoints.size(); ++glyph ) {
            const auto codePoint{ codePoints[glyph] };
            const core::f32 shift{ pen - std::floor( pen ) };
            int x0{};
            int y0{};
            int x1{};
            int y1{};
            stbtt_GetCodepointBitmapBoxSubpixel( mFont.get(), codePoint, scale, scale, shift, 0.0f, &x0, &y0, &x1, &y1 );

            const int glyphWidth{ x1 - x0 };
            const int glyphHeight{ y1 - y0 };

            if ( glyphWidth > 0 && glyphHeight > 0 ) {
                glyphCoverage.assign( static_cast<core::usize>( glyphWidth * glyphHeight ), 0 );
                stbtt_MakeCodepointBitmapSubpixel( mFont.get(), glyphCoverage.data(), glyphWidth, glyphHeight, glyphWidth, scale, scale, shift, 0.0f, codePoint );

                const int left{ static_cast<int>( std::floor( pen ) ) + x0 };
                const int top{ baseline + y0 };

                for ( int y{ std::max( 0, -top ) }; y < glyphHeight && top + y < height; ++y ) {
                    for ( int x{ std::max( 0, -left ) }; x < glyphWidth && left + x < width; ++x ) {
                        auto &target{ coverage[static_cast<core::usize>( ( top + y ) * width + left + x )] };
                        target = std::max( target, glyphCoverage[static_cast<core::usize>( y * glyphWidth + x )] );
                    }
                }
            }

            int advance{};
            int bearing{};
            stbtt_GetCodepointHMetrics( mFont.get(), codePoint, &advance, &bearing );
            pen += static_cast<core::f32>( advance ) * scale;

            if ( glyph + 1 < codePoints.size() ) {
                pen += static_cast<core::f32>( stbtt_GetCodepointKernAdvance( mFont.get(), codePoint, codePoints[glyph + 1] ) ) * scale;
            }
        }

        // The colour in every pixel, the coverage as alpha.
        eastl::vector<core::u8> pixels( coverage.size() * 4 );

        for ( core::usize pixel{}; pixel < coverage.size(); ++pixel ) {
            pixels[pixel * 4 + 0] = static_cast<core::u8>( ( color >> 16 ) & 0xFF );
            pixels[pixel * 4 + 1] = static_cast<core::u8>( ( color >> 8 ) & 0xFF );
            pixels[pixel * 4 + 2] = static_cast<core::u8>( color & 0xFF );
            pixels[pixel * 4 + 3] = coverage[pixel];
        }

        Text result{ .mWidth = static_cast<core::f32>( width ), .mHeight = static_cast<core::f32>( height ) };

        if ( auto *surface{ SDL_CreateSurfaceFrom( width, height, SDL_PIXELFORMAT_RGBA32, pixels.data(), width * 4 ) } ) {
            result.mTexture = SDL_CreateTextureFromSurface( mRenderer, surface );
            SDL_DestroySurface( surface );
        }

        if ( result.mTexture ) {
            SDL_SetTextureBlendMode( result.mTexture, SDL_BLENDMODE_BLEND );
        }

        return result;
    }

    auto SplashWindow::DestroyText( Text &text ) -> void {
        if ( text.mTexture ) {
            SDL_DestroyTexture( text.mTexture );
        }

        text = {};
    }

    // ( x, y ) in window points; the text's own size is in pixels.
    auto SplashWindow::DrawLabel( const Text &text, core::f32 x, core::f32 y ) -> void {
        if ( !text.mTexture ) {
            return;
        }

        const SDL_FRect target{ x * mDensity, y * mDensity, text.mWidth, text.mHeight };
        SDL_RenderTexture( mRenderer, text.mTexture, nullptr, &target );
    }

    auto SplashWindow::DrawPictures() -> void {
        if ( mPictures.size() > 1 && SDL_GetTicks() - mPictureTime >= kPictureMilliseconds ) {
            ShowNextPicture();
        }

        const SDL_FRect area{ kPanelWidth * mDensity, 0.0f, kPictureWidth * mDensity, kHeight * mDensity };

        // The first picture is there at once; a later one comes in over the one before.
        if ( mPreviousPicture ) {
            SDL_RenderTexture( mRenderer, mPreviousPicture, nullptr, &area );
        }

        if ( mPicture ) {
            const auto age{ static_cast<core::f32>( SDL_GetTicks() - mPictureTime ) / static_cast<core::f32>( kPictureFadeMilliseconds ) };
            SDL_SetTextureAlphaModFloat( mPicture, mPreviousPicture ? std::min( age, 1.0f ) : 1.0f );
            SDL_RenderTexture( mRenderer, mPicture, nullptr, &area );
        }

        // The panel runs out into the picture.
        const auto solid{ GetFloatColor( kBackgroundColor, 1.0f ) };
        const auto clear{ GetFloatColor( kBackgroundColor, 0.0f ) };
        const auto right{ area.x + kPanelFadeWidth * mDensity };
        const SDL_Vertex corners[]{
            { { area.x, 0.0f }, solid, {} },
            { { right, 0.0f }, clear, {} },
            { { right, area.h }, clear, {} },
            { { area.x, area.h }, solid, {} },
        };
        static constexpr int kIndices[]{ 0, 1, 2, 0, 2, 3 };
        SDL_SetRenderDrawBlendMode( mRenderer, SDL_BLENDMODE_BLEND );
        SDL_RenderGeometry( mRenderer, nullptr, corners, static_cast<int>( std::size( corners ) ), kIndices, static_cast<int>( std::size( kIndices ) ) );
    }

    auto SplashWindow::Draw() -> void {
        SetDrawColor( mRenderer, kBackgroundColor );
        SDL_RenderClear( mRenderer );

        if ( !mPictures.empty() ) {
            DrawPictures();
        }

        if ( mPanel ) {
            const auto width{ mPictures.empty() ? kWidth : kPanelWidth };
            const SDL_FRect area{ 0.0f, 0.0f, static_cast<core::f32>( width ) * mDensity, kHeight * mDensity };
            SDL_RenderTexture( mRenderer, mPanel, nullptr, &area );
        }

        DrawLabel( mVersion, kMargin, kVersionY );

        for ( core::usize line{}; line < mFailure.size(); ++line ) {
            DrawLabel( mFailure[line], kMargin, kFailureY + static_cast<core::f32>( line ) * kTextHeight * kLineSpacing );
        }

        DrawLabel( mStep, kMargin, kStepY );

        const SDL_FRect track{ kMargin * mDensity, kBarY * mDensity, mBarWidth * mDensity, kBarHeight * mDensity };
        SetDrawColor( mRenderer, kTrackColor );
        SDL_RenderFillRect( mRenderer, &track );

        const SDL_FRect filled{ track.x, track.y, track.w * std::clamp( mFraction, 0.0f, 1.0f ), track.h };
        SetDrawColor( mRenderer, mFailure.empty() ? kAccentColor : kFailureColor );
        SDL_RenderFillRect( mRenderer, &filled );

        SDL_RenderPresent( mRenderer );
    }

    auto SplashWindow::SetProgress( core::f32 fraction ) -> void {
        // The bar only moves forward, even when a later stage reports from zero.
        mFraction = std::max( mFraction, fraction );
        Update();
    }

    auto SplashWindow::Update() -> void {
        // Between two pieces of work the last one stays, instead of an empty line.
        if ( auto step{ core::WorkStatus::GetText() }; !step.empty() && step != mStepText ) {
            mStepText = eastl::move( step );
            DestroyText( mStep );
            mStep = MakeText( mStepText, kTextColor );
        }

        // Keeps the system from flagging the process as not responding; events stay queued for the editor.
        SDL_PumpEvents();
        Draw();
    }

    auto SplashWindow::ShowFailure( eastl::string_view message ) -> void {
        // Words wrap at the bar's width.
        const auto widthOf = [this]( eastl::string_view text ) {
            auto measured{ MakeText( text, kFailureColor ) };
            const auto width{ measured.mWidth / mDensity };
            DestroyText( measured );
            return width;
        };

        eastl::string line{};
        eastl::string_view rest{ message };

        while ( !rest.empty() ) {
            const auto space{ rest.find( ' ' ) };
            const auto word{ rest.substr( 0, space ) };
            rest = space == eastl::string_view::npos ? eastl::string_view{} : rest.substr( space + 1 );

            const eastl::string candidate{ line.empty() ? eastl::string{ word } : line + " " + eastl::string{ word } };

            if ( !line.empty() && widthOf( candidate ) > mBarWidth ) {
                mFailure.push_back( MakeText( line, kFailureColor ) );
                line = word;
            }
            else {
                line = candidate;
            }
        }

        if ( !line.empty() ) {
            mFailure.push_back( MakeText( line, kFailureColor ) );
        }

        mFraction = 1.0f;
        DestroyText( mStep );
        mStepText = "Mikoto could not start. Press any key to close.";
        mStep = MakeText( mStepText, kTextColor );
        Draw();

        for ( ;; ) {
            SDL_Event event{};

            if ( !SDL_WaitEventTimeout( &event, kFailureWaitMilliseconds ) ) {
                continue;
            }

            if ( event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                 event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ) {
                return;
            }

            if ( event.type == SDL_EVENT_WINDOW_EXPOSED ) {
                Draw();
            }
        }
    }
}// namespace mikoto::editor
