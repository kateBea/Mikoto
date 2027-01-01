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


#ifndef MIKOTO_SCRIPTING_GAME_SETTINGS_HH
#define MIKOTO_SCRIPTING_GAME_SETTINGS_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Graphics/Core/QualityDescription.hh>

namespace mikoto::platform {
    class IWindow;
}

namespace mikoto::graphics {
    struct SceneRenderSettings;
}

namespace mikoto::scripting {

    /** How the game covers the screen. */
    enum class GameWindowMode : core::u8 {
        eWindowed,
        eFullscreen,
        eBorderless,
    };

    /** How sharp shadows are. */
    enum class GameShadowQuality : core::u8 {
        eLow,
        eMedium,
        eHigh,
        eUltra,
    };

    /** How edges are smoothed. Saved by number: new ones go at the end. */
    enum class GameAntiAliasing : core::u8 {
        eOff,
        eMsaa2x,
        eMsaa4x,
        eMsaa8x,
        eTemporal,
        eDlaa, /**< eTemporal on GPU Devices that can't */
        eSmaa,
    };

    /** The size the game is drawn at, before it is scaled to the window. */
    enum class GameRenderResolution : core::u8 {
        e720p,
        e1080p,
        e1440p,
        e2160p,
    };

    /** How finely ray-traced bounced light and reflections are traced. */
    enum class GameIndirectLightQuality : core::u8 {
        eFast,
        eBalanced,
        eBest,
    };

    /** What the overlay about the GPU Device's work tells. */
    enum class GameGpuOverlay : core::u8 {
        eOff,
        eTime,
        eGroups,
        ePasses,
    };

    /** A window size a settings menu offers. */
    struct GameResolution {
        core::i32 mWidth{};
        core::i32 mHeight{};
    };

    /** A named volume a game keeps for its own sources ( music, effects ), from 0 to 1. */
    struct GameVolume {
        eastl::string mName{};
        core::f32 mValue{ 1.0f };

        auto operator==( const GameVolume & ) const -> bool = default;
    };

    /** What a player chooses in a game's settings menu. */
    struct GameSettingsValues {
        GameWindowMode mWindowMode{ GameWindowMode::eWindowed };
        core::i32 mWidth{ 1920 };
        core::i32 mHeight{ 1080 };
        bool mVSync{ true };

        /** Frames per second at most; 0 is no cap. */
        core::i32 mFrameCap{};

        graphics::RenderQuality mPreset{ graphics::RenderQuality::eHigh };

        // Shadows and occlusion.
        GameShadowQuality mShadowQuality{ GameShadowQuality::eMedium };
        bool mShadows{ true };
        bool mAmbientOcclusion{ true };

        GameAntiAliasing mAntiAliasing{ GameAntiAliasing::eOff };
        GameRenderResolution mRenderResolution{ GameRenderResolution::e1080p };

        bool mBloom{ true };
        bool mRayTracedShadows{};

        /** Whether light bounces at all, and how, is the project's to say: a game must look the same for everyone. */
        GameIndirectLightQuality mIndirectLightQuality{ GameIndirectLightQuality::eBalanced };

        GameGpuOverlay mGpuOverlay{ GameGpuOverlay::eOff };

        core::f32 mMasterVolume{ 1.0f };
        eastl::vector<GameVolume> mVolumes{};

        auto operator==( const GameSettingsValues & ) const -> bool = default;
    };

    /**
     * The player's graphics and audio settings, as Unity's Screen, QualitySettings
     * and AudioListener.volume give scripts. Scripts change them through the GameSettings API;
     * they take effect at once and Save writes them to a file per user and per project, which the
     * built game reads and applies at startup.
     *
     * The window ( mode, size ), VSync and the frame cap belong to the built game: in the editor
     * they are kept and saved but not applied, so Play never resizes or retimes the editor. The
     * quality settings start as the project's; those the player changes apply to the game's
     * renderer ( the Game view in the editor ) over the project's renderer settings; the master volume applies everywhere.
     */
    class GameSettings final {
    public:
        MKT_NODISCARD static auto Get() -> const GameSettingsValues &;

        /** The settings before the player changes any: the project's quality. */
        MKT_NODISCARD static auto GetDefaults() -> const GameSettingsValues &;

        /** Takes the project's quality as the defaults; call it before Load. */
        static auto SetProject( const graphics::SceneRenderSettings &project ) -> void;

        /** Takes @p values, applies them and counts a revision. */
        static auto Set( const GameSettingsValues &values ) -> void;

        /** The values that a preset stands for ( graphics::QualityDescription ), the rest of @p base kept. */
        MKT_NODISCARD static auto WithPreset( GameSettingsValues base, graphics::RenderQuality preset ) -> GameSettingsValues;

        /** Counts every change, so renderers know to apply the settings again. */
        MKT_NODISCARD static auto GetRevision() -> core::u64;

        /** Reads the saved settings for the open project, or the defaults; then applies. */
        static auto Load() -> void;

        /** Writes the settings for the open project; false when the file cannot be written. */
        static auto Save() -> bool;

        /** The file the settings live in: the user's configuration folder, per project. The
         * editor keeps its own file, so testing a menu in Play never changes a player's settings.
         */
        MKT_NODISCARD static auto GetFilePath() -> filesystem::Path;

        /** The player's folder of this project, for settings and saved games; empty when the system has none. */
        MKT_NODISCARD static auto GetUserFolder() -> filesystem::Path;

        /** The built game's window; without one ( the editor ) window settings are not applied. */
        static auto SetWindow( platform::IWindow *window ) -> void;

        /** The game's renderer settings: @p settings ( the project's ) with the quality values the
         * player changed over them.
         */
        static auto ApplyTo( graphics::SceneRenderSettings &settings ) -> void;

        /** Whether the GPU can trace rays, so RayTracedShadows can be on. */
        MKT_NODISCARD static auto IsRayTracingSupported() -> bool;

        /** Sleeps out the rest of the frame under the frame cap; the built game calls it once a
         * frame.
         */
        static auto WaitForFrameCap() -> void;

        /** Window sizes a settings menu offers: common 16:9 sizes. */
        MKT_NODISCARD static auto GetResolutions() -> eastl::span<const GameResolution>;

    private:
        // [Internal usage]
        static auto Apply() -> void;
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_SETTINGS_HH
