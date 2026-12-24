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
        /** The background at twice the window's size: panel, logo, credits and art. */
        filesystem::Path mImage{};
        /** A TrueType font for the version, the step and a failure. */
        filesystem::Path mFont{};
        eastl::string mVersion{};
    };

    /**
     * The window shown while the editor starts, before the main window.
     *
     * It is drawn with SDL's own renderer, since the engine's renderer is one of the services
     * still starting, and its text is rasterized with stb_truetype. The static parts ( logo,
     * credits, art ) are one image; the version, the current step and a progress bar are drawn
     * over it. Calls belong to the main thread.
     */
    class SplashWindow final : public core::INonCopyable, public core::INonMoveable {
    public:
        /**
         * Shows how far startup has come and keeps the window responsive.
         * @param fraction Progress from 0 to 1.
         * @param step What is starting now.
         */
        auto SetProgress( core::f32 fraction, eastl::string_view step ) -> void;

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
        auto DestroyText( Text &text ) -> void;
        auto DrawText( const Text &text, core::f32 x, core::f32 y ) -> void;

        MKT_NODISCARD auto MakeText( eastl::string_view text, core::u32 color ) -> Text;

    private:
        SDL_Window *mWindow{};
        SDL_Renderer *mRenderer{};
        SDL_Texture *mBackground{};
        core::f32 mDensity{ 1.0f };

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
