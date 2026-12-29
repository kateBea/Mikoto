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

#ifndef MIKOTO_EDITOR_APPLICATION_SPLASH_WINDOW_HH
#define MIKOTO_EDITOR_APPLICATION_SPLASH_WINDOW_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>

struct SDL_Window;
struct SDL_Renderer;
struct SDL_Texture;
struct stbtt_fontinfo;

namespace mikoto::editor {

    /** What the splash window shows. */
    struct SplashDescription {
        /** The left side at twice its size: logo and credits. */
        filesystem::Path mPanel{};
        /** A folder of pictures ( PNG or JPEG, 860 x 920 ), shown one after another beside the panel. */
        filesystem::Path mPictures{};
        /** The whole splash at twice its size, for when there are no pictures. */
        filesystem::Path mBanner{};
        /** A TrueType font for the version, the step and a failure. */
        filesystem::Path mFont{};
        eastl::string mVersion{};
    };

    /**
     * The window shown while the editor starts, before the main window.
     *
     * It is drawn with SDL's own renderer, since the engine's renderer is one of the services
     * still starting, and its text is rasterized with stb_truetype. Logo and credits are one image;
     * the version, the current step and a progress bar are drawn over it. Beside it pictures take
     * turns, beginning with another one at each start. Calls belong to the main thread.
     */
    class SplashWindow final : public core::INonCopyable, public core::INonMoveable {
    public:
        /**
         * Shows how far startup has come.
         * @param fraction Progress from 0 to 1.
         */
        auto SetProgress( core::f32 fraction ) -> void;

        /** Shows what is being worked on ( core::WorkStatus ) and keeps the window responsive. */
        auto Update() -> void;

        /**
         * Shows why startup failed and waits until the user closes the splash
         * ( a key, a click or the window's close ).
         */
        auto ShowFailure( eastl::string_view message ) -> void;

        /**
         * Opens the splash.
         * @return The window, or null when it cannot be shown: the editor then starts without it.
         */
        MKT_NODISCARD static auto Create( const SplashDescription &description ) -> eastl::unique_ptr<SplashWindow>;

        ~SplashWindow();

    private:
        // [Internal types]
        struct Text {
            SDL_Texture *mTexture{};
            core::f32 mWidth{};
            core::f32 mHeight{};
        };

    private:
        // [Internal usage]
        SplashWindow() = default;

        auto Draw() -> void;
        auto DrawPictures() -> void;
        auto FindPictures( const filesystem::Path &folder ) -> void;

        /** Moves on to the next picture that can be read; the current one fades out under it. */
        auto ShowNextPicture() -> void;

        MKT_NODISCARD auto LoadTexture( const filesystem::Path &path ) -> SDL_Texture *;
        auto DestroyText( Text &text ) -> void;
        auto DrawLabel( const Text &text, core::f32 x, core::f32 y ) -> void;

        MKT_NODISCARD auto MakeText( eastl::string_view text, core::u32 color ) -> Text;

    private:
        SDL_Window *mWindow{};
        SDL_Renderer *mRenderer{};
        SDL_Texture *mPanel{};// Or the banner, without pictures.
        SDL_Texture *mPicture{};
        SDL_Texture *mPreviousPicture{};
        eastl::vector<filesystem::Path> mPictures{};
        core::usize mNextPicture{};
        core::u64 mPictureTime{};// When the current one came, in SDL's milliseconds.
        core::f32 mDensity{ 1.0f };
        core::f32 mBarWidth{};// Text wraps at it too.

        // stb_truetype reads the font's bytes in place: they live as long as the font.
        eastl::vector<core::u8> mFontData{};
        eastl::unique_ptr<stbtt_fontinfo> mFont{};

        Text mVersion{};
        Text mStep{};
        eastl::string mStepText{};
        eastl::vector<Text> mFailure{};
        core::f32 mFraction{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SPLASH_WINDOW_HH
