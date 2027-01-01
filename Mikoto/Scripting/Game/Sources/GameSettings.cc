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
#include <array>
#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <thread>
#include <type_traits>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <fmt/format.h>

#include <Core/Profiler.hh>
#include <Core/YamlParser.hh>

#include <Engine/RuntimeConsole.hh>

#include <Platform/Window.hh>

#if MIKOTO_MODULE_AUDIO
    #include <Audio/AudioDevice.hh>
    #include <Audio/AudioService.hh>
#endif

#if MIKOTO_MODULE_RENDERER
    #include <Renderer/Core/RenderSystem.hh>
    #include <Renderer/Core/SceneRenderer.hh>
    #include <Renderer/Rhi/GpuDevice.hh>
#endif

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Game/GameControls.hh>
#include <Scripting/Game/GameSettings.hh>

namespace mikoto::scripting {

    // The per-user folder is SDL's preference path: %APPDATA%/Mikoto/<project> on Windows,
    // ~/.local/share/Mikoto/<project> on Linux. https://wiki.libsdl.org/SDL3/SDL_GetPrefPath
    static constexpr const char *kOrganization{ "Mikoto" };
    static constexpr const char *kGameFile{ "Settings.yaml" };
    static constexpr const char *kEditorFile{ "Settings ( Editor Play ).yaml" };
    static constexpr core::i32 kFileVersion{ 1 };
    static constexpr eastl::string_view kConsoleCategory{ "Script" };

    // A window never goes below this, whatever a file says.
    static constexpr core::i32 kMinimumWindowSize{ 320 };
    static constexpr core::i32 kMaximumFrameCap{ 1000 };

    // The frame cap sleeps until this close to the frame's end, then spins: Windows' sleep can
    // overshoot by about a millisecond.
    static constexpr std::chrono::microseconds kSpinMargin{ 1500 };

    static constexpr std::array kResolutions{
        GameResolution{ 1280, 720 },
        GameResolution{ 1600, 900 },
        GameResolution{ 1920, 1080 },
        GameResolution{ 2560, 1440 },
        GameResolution{ 3840, 2160 },
    };

    static GameSettingsValues sValues{};

    // The defaults with the project's quality: what the game shows until the player changes a value.
    static GameSettingsValues sDefaults{};
    static core::u64 sRevision{ 1 };
    static platform::IWindow *sWindow{};

    // What the window and the swap chain last took, so Apply changes only what changed.
    struct AppliedWindow {
        GameWindowMode mMode{};
        core::i32 mWidth{};
        core::i32 mHeight{};
        bool mVSync{};
        bool mValid{};
    };

    static AppliedWindow sApplied{};
    static std::chrono::steady_clock::time_point sFrameEnd{};

    static auto Report( engine::ConsoleLogLevel level, const eastl::string &message ) -> void {
        if ( auto *console{ engine::RuntimeConsole::GetPtr() } ) {
            console->AddLog( level, message.c_str(), kConsoleCategory );
        }
    }

    static auto Sanitize( GameSettingsValues values ) -> GameSettingsValues {
        values.mWidth = std::max( values.mWidth, kMinimumWindowSize );
        values.mHeight = std::max( values.mHeight, kMinimumWindowSize );
        values.mFrameCap = std::clamp( values.mFrameCap, 0, kMaximumFrameCap );
        values.mMasterVolume = std::clamp( values.mMasterVolume, 0.0f, 1.0f );

        for ( auto &volume: values.mVolumes ) {
            volume.mValue = std::clamp( volume.mValue, 0.0f, 1.0f );
        }

        return values;
    }

#if MIKOTO_MODULE_RENDERER
    static auto GetAntiAliasing( const renderer::QualityDescription &quality ) -> GameAntiAliasing {
        switch ( quality.mAntiAliasing ) {
            case renderer::AntiAliasing::eTemporal:
                return GameAntiAliasing::eTemporal;
            case renderer::AntiAliasing::eDlaa:
                return GameAntiAliasing::eDlaa;
            case renderer::AntiAliasing::eSmaa:
                return GameAntiAliasing::eSmaa;
            default:
                // Off, then the numbers of samples in order; 16 shows as the most a menu offers.
                return static_cast<GameAntiAliasing>( std::min( static_cast<core::u32>( quality.GetSceneMultisampling() ), static_cast<core::u32>( GameAntiAliasing::eMsaa8x ) ) );
        }
    }

    // The renderer's quality in the words of a settings menu.
    static auto ReadQuality( GameSettingsValues &values, const renderer::QualityDescription &quality ) -> void {
        // The game's enums list the renderer's values in order; what a menu doesn't offer shows as its highest.
        const auto convert = []<typename To>( auto value, To highest ) -> To {
            return static_cast<To>( std::min( static_cast<core::u32>( value ), static_cast<core::u32>( highest ) ) );
        };

        values.mShadowQuality = convert( quality.mShadowQuality, GameShadowQuality::eUltra );
        values.mShadows = quality.mCascadedShadowsEnabled;
        values.mAmbientOcclusion = quality.mAmbientOcclusion != renderer::AmbientOcclusionMethod::eNone;
        values.mAntiAliasing = GetAntiAliasing( quality );
        values.mRenderResolution = convert( quality.mResolution, GameRenderResolution::e2160p );
        values.mBloom = quality.mBloom;
        values.mRayTracedShadows = quality.mRayTracedShadows && GameSettings::IsRayTracingSupported();
        values.mIndirectLightQuality = convert( quality.mIndirectQuality, GameIndirectLightQuality::eBest );
    }
#endif

    auto GameSettings::Get() -> const GameSettingsValues & {
        return sValues;
    }

    auto GameSettings::GetDefaults() -> const GameSettingsValues & {
        return sDefaults;
    }

    auto GameSettings::SetProject( const renderer::SceneRenderSettings &project ) -> void {
        sDefaults = {};

#if MIKOTO_MODULE_RENDERER
        sDefaults.mPreset = renderer::RenderQuality::eCustom;
        ReadQuality( sDefaults, project.mQuality );
#else
        ( void )project;
#endif
    }

    auto GameSettings::Set( const GameSettingsValues &values ) -> void {
        const auto sanitized{ Sanitize( values ) };

        if ( sanitized == sValues ) {
            return;
        }

        sValues = sanitized;
        ++sRevision;
        Apply();
    }

    auto GameSettings::WithPreset( GameSettingsValues base, const renderer::RenderQuality preset ) -> GameSettingsValues {
        base.mPreset = preset;

#if MIKOTO_MODULE_RENDERER
        if ( preset != renderer::RenderQuality::eCustom ) {
            ReadQuality( base, renderer::QualityDescription::GetPresetDescription( preset ) );
        }
#endif

        return base;
    }

    auto GameSettings::GetRevision() -> core::u64 {
        return sRevision;
    }

    auto GameSettings::GetUserFolder() -> filesystem::Path {
        const auto project{ ProjectScripts::GetDirectory().GetPathTyped<std::filesystem::path>().filename().u8string() };
        char *folder{ SDL_GetPrefPath( kOrganization, reinterpret_cast<const char *>( project.c_str() ) ) };

        if ( folder == nullptr ) {
            return {};
        }

        // SDL gives UTF-8.
        const std::u8string utf8{ reinterpret_cast<const char8_t *>( folder ) };
        SDL_free( folder );
        return filesystem::Path{ std::filesystem::path{ utf8 } };
    }

    auto GameSettings::GetFilePath() -> filesystem::Path {
        const auto folder{ GetUserFolder() };
        const auto *file{ ProjectScripts::IsEditor() ? kEditorFile : kGameFile };
        return folder.IsEmpty() ? folder : filesystem::Path{ folder.GetPathTyped<std::filesystem::path>() / file };
    }

    auto GameSettings::Load() -> void {
        MKT_BEGIN_PROFILER();

        auto values{ sDefaults };
        const auto path{ GetFilePath() };
        GameControls::ResetAll();

        try {
            if ( !path.IsEmpty() && std::filesystem::exists( path.GetPathTyped<std::filesystem::path>() ) ) {
                const auto document{ core::YamlParser::ParseFile( path.GetPathTyped<std::filesystem::path>().string() ) };
                const auto window{ document["Window"] };
                const auto quality{ document["Quality"] };
                const auto audio{ document["Audio"] };

                values.mWindowMode = static_cast<GameWindowMode>( std::clamp( window["Mode"].as<core::i32>( 0 ), 0, static_cast<core::i32>( GameWindowMode::eBorderless ) ) );
                values.mWidth = window["Width"].as<core::i32>( values.mWidth );
                values.mHeight = window["Height"].as<core::i32>( values.mHeight );
                values.mVSync = window["VSync"].as<bool>( values.mVSync );
                values.mFrameCap = window["FrameCap"].as<core::i32>( values.mFrameCap );
                values.mGpuOverlay = static_cast<GameGpuOverlay>( std::clamp( window["GpuOverlay"].as<core::i32>( 0 ), 0, static_cast<core::i32>( GameGpuOverlay::ePasses ) ) );

                // The file holds only what the player changed; the rest follows the project.
                const auto readQuality = [&quality]<typename Value>( core::cstr key, Value fallback, Value highest ) -> Value {
                    const auto value{ quality[key].as<core::i32>( static_cast<core::i32>( fallback ) ) };
                    return static_cast<Value>( std::clamp( value, 0, static_cast<core::i32>( highest ) ) );
                };

                values = WithPreset( values, readQuality( "Preset", values.mPreset, renderer::RenderQuality::eCustom ) );
                values.mShadowQuality = readQuality( "ShadowQuality", values.mShadowQuality, GameShadowQuality::eUltra );
                values.mShadows = quality["Shadows"].as<bool>( values.mShadows );
                values.mAmbientOcclusion = quality["AmbientOcclusion"].as<bool>( values.mAmbientOcclusion );
                values.mAntiAliasing = readQuality( "AntiAliasing", values.mAntiAliasing, GameAntiAliasing::eSmaa );
                values.mRenderResolution = readQuality( "RenderResolution", values.mRenderResolution, GameRenderResolution::e2160p );
                values.mBloom = quality["Bloom"].as<bool>( values.mBloom );
                values.mRayTracedShadows = quality["RayTracedShadows"].as<bool>( values.mRayTracedShadows );
                values.mIndirectLightQuality = readQuality( "IndirectLightQuality", values.mIndirectLightQuality, GameIndirectLightQuality::eBest );

                GameControls::Deserialize( document["Controls"] );

                values.mMasterVolume = audio["Master"].as<core::f32>( values.mMasterVolume );

                if ( const auto volumes{ audio["Volumes"] }; volumes && volumes.IsMap() ) {
                    for ( const auto &entry: volumes ) {
                        values.mVolumes.push_back( { .mName = entry.first.as<std::string>().c_str(), .mValue = entry.second.as<core::f32>( 1.0f ) } );
                    }
                }
            }
        }
        catch ( const std::exception &error ) {
            Report( engine::ConsoleLogLevel::eWarning, fmt::format( "Game settings: {} could not be read ( {} ); using the defaults", path.GetC_Str(), error.what() ).c_str() );
            values = sDefaults;
        }

        sValues = Sanitize( values );
        ++sRevision;
        sApplied.mValid = false;
        Apply();
    }

    auto GameSettings::Save() -> bool {
        MKT_BEGIN_PROFILER();

        const auto path{ GetFilePath() };

        if ( path.IsEmpty() ) {
            return false;
        }

        yaml::Emitter out{};
        out << yaml::kBeginMap;
        out << yaml::kKey << "Version" << yaml::kValue << kFileVersion;
        out << yaml::kKey << "Window" << yaml::kValue << yaml::kBeginMap;
        out << yaml::kKey << "Mode" << yaml::kValue << static_cast<core::i32>( sValues.mWindowMode );
        out << yaml::kKey << "Width" << yaml::kValue << sValues.mWidth;
        out << yaml::kKey << "Height" << yaml::kValue << sValues.mHeight;
        out << yaml::kKey << "VSync" << yaml::kValue << sValues.mVSync;
        out << yaml::kKey << "FrameCap" << yaml::kValue << sValues.mFrameCap;
        out << yaml::kKey << "GpuOverlay" << yaml::kValue << static_cast<core::i32>( sValues.mGpuOverlay );
        out << yaml::kEndMap;
        out << yaml::kKey << "Quality" << yaml::kValue << yaml::kBeginMap;

        // Only what the player changed, so the rest keeps following the project.
        const auto writeQuality = [&out]( core::cstr key, auto value, auto fallback ) -> void {
            if ( value != fallback ) {
                out << yaml::kKey << key << yaml::kValue;

                if constexpr ( std::is_same_v<decltype( value ), bool> ) {
                    out << value;
                }
                else {
                    out << static_cast<core::i32>( value );
                }
            }
        };

        // A chosen preset sets every value on load, so what differs from it is what gets saved.
        const auto base{ WithPreset( sDefaults, sValues.mPreset ) };
        writeQuality( "Preset", sValues.mPreset, sDefaults.mPreset );
        writeQuality( "ShadowQuality", sValues.mShadowQuality, base.mShadowQuality );
        writeQuality( "Shadows", sValues.mShadows, base.mShadows );
        writeQuality( "AmbientOcclusion", sValues.mAmbientOcclusion, base.mAmbientOcclusion );
        writeQuality( "AntiAliasing", sValues.mAntiAliasing, base.mAntiAliasing );
        writeQuality( "RenderResolution", sValues.mRenderResolution, base.mRenderResolution );
        writeQuality( "Bloom", sValues.mBloom, base.mBloom );
        writeQuality( "RayTracedShadows", sValues.mRayTracedShadows, base.mRayTracedShadows );
        writeQuality( "IndirectLightQuality", sValues.mIndirectLightQuality, base.mIndirectLightQuality );
        out << yaml::kEndMap;
        out << yaml::kKey << "Audio" << yaml::kValue << yaml::kBeginMap;
        out << yaml::kKey << "Master" << yaml::kValue << sValues.mMasterVolume;
        out << yaml::kKey << "Volumes" << yaml::kValue << yaml::kBeginMap;

        for ( const auto &volume: sValues.mVolumes ) {
            out << yaml::kKey << volume.mName.c_str() << yaml::kValue << volume.mValue;
        }

        out << yaml::kEndMap << yaml::kEndMap;
        out << yaml::kKey << "Controls" << yaml::kValue;
        GameControls::Serialize( out );
        out << yaml::kEndMap;

        std::ofstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };

        if ( !stream ) {
            Report( engine::ConsoleLogLevel::eError, fmt::format( "Game settings: {} could not be written", path.GetC_Str() ).c_str() );
            return false;
        }

        stream << out.c_str() << '\n';
        return static_cast<bool>( stream );
    }

    auto GameSettings::SetWindow( platform::IWindow *window ) -> void {
        sWindow = window;
        sApplied.mValid = false;
        Apply();
    }

    auto GameSettings::IsRayTracingSupported() -> bool {
#if MIKOTO_MODULE_RENDERER
        const auto *render{ renderer::RenderSystem::GetPtr() };
        const auto *device{ render ? render->GetGpuDevice() : nullptr };
        return device && device->IsFeatureSupported( renderer::rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines );
#else
        return false;
#endif
    }

    auto GameSettings::ApplyTo( renderer::SceneRenderSettings &settings ) -> void {
#if MIKOTO_MODULE_RENDERER
        static constexpr std::array kShadowQualities{ renderer::ShadowMapQuality::eLow, renderer::ShadowMapQuality::eMedium, renderer::ShadowMapQuality::eHigh,
            renderer::ShadowMapQuality::eUltra };
        static constexpr std::array kSamples{ renderer::rhi::Multisampling::eMsaaX1, renderer::rhi::Multisampling::eMsaaX2, renderer::rhi::Multisampling::eMsaaX4,
            renderer::rhi::Multisampling::eMsaaX8 };
        static constexpr std::array kResolutionsByQuality{ renderer::rhi::RenderResolution::e720P, renderer::rhi::RenderResolution::e1080P, renderer::rhi::RenderResolution::e1440P,
            renderer::rhi::RenderResolution::e3120P };

        auto &quality{ settings.mQuality };

        // A value the player left alone keeps the project's own setting.
        if ( sValues.mShadowQuality != sDefaults.mShadowQuality ) {
            quality.mShadowQuality = kShadowQualities[static_cast<core::usize>( sValues.mShadowQuality )];
        }

        if ( sValues.mShadows != sDefaults.mShadows ) {
            quality.mCascadedShadowsEnabled = sValues.mShadows;
        }

        if ( sValues.mAntiAliasing != sDefaults.mAntiAliasing ) {
            switch ( sValues.mAntiAliasing ) {
                case GameAntiAliasing::eOff:
                    quality.mAntiAliasing = renderer::AntiAliasing::eNone;
                    break;
                case GameAntiAliasing::eTemporal:
                    quality.mAntiAliasing = renderer::AntiAliasing::eTemporal;
                    break;
                case GameAntiAliasing::eDlaa:
                    quality.mAntiAliasing = renderer::AntiAliasing::eDlaa;
                    break;
                case GameAntiAliasing::eSmaa:
                    quality.mAntiAliasing = renderer::AntiAliasing::eSmaa;
                    break;
                default:
                    quality.mAntiAliasing = renderer::AntiAliasing::eMsaa;
                    quality.mMultisampling = kSamples[static_cast<core::usize>( sValues.mAntiAliasing )];
                    break;
            }
        }

        if ( sValues.mRenderResolution != sDefaults.mRenderResolution ) {
            quality.mResolution = kResolutionsByQuality[static_cast<core::usize>( sValues.mRenderResolution )];
        }

        if ( sValues.mBloom != sDefaults.mBloom ) {
            quality.mBloom = sValues.mBloom;
        }

        // On in a project without ambient occlusion takes CORTAO.
        if ( sValues.mAmbientOcclusion != sDefaults.mAmbientOcclusion ) {
            quality.mAmbientOcclusion = sValues.mAmbientOcclusion ? renderer::AmbientOcclusionMethod::eCortao : renderer::AmbientOcclusionMethod::eNone;
        }

        if ( sValues.mRayTracedShadows != sDefaults.mRayTracedShadows ) {
            quality.mRayTracedShadows = sValues.mRayTracedShadows && IsRayTracingSupported();
        }

        if ( sValues.mIndirectLightQuality != sDefaults.mIndirectLightQuality ) {
            quality.mIndirectQuality = static_cast<renderer::IndirectLightingQuality>( sValues.mIndirectLightQuality );
        }

        // The low preset takes simpler meshes earlier.
        if ( sValues.mPreset == renderer::RenderQuality::eLow && quality.mLodError > 0.0f ) {
            quality.mLodError = std::max( quality.mLodError, renderer::QualityDescription::GetPresetDescription( sValues.mPreset ).mLodError );
        }

        if ( sValues.mGpuOverlay != sDefaults.mGpuOverlay ) {
            settings.mView.mGpuOverlay = static_cast<renderer::GpuOverlayDetail>( sValues.mGpuOverlay );
        }

        settings.Sanitize();
#else
        ( void )settings;
#endif
    }

    auto GameSettings::Apply() -> void {
#if MIKOTO_MODULE_AUDIO
        if ( auto *audio{ audio::AudioService::GetPtr() } ) {
            if ( auto *device{ audio->GetDevice() } ) {
                device->SetMasterVolume( sValues.mMasterVolume );
            }
        }
#endif

        // The editor's window is the editor's: only the built game's window follows.
        if ( sWindow == nullptr ) {
            return;
        }

        static constexpr std::array kModes{ platform::ScreenMode::eWindowed, platform::ScreenMode::eFullScreen, platform::ScreenMode::eBorderless };
        const auto &values{ sValues };

        if ( !sApplied.mValid || sApplied.mMode != values.mWindowMode ) {
            sWindow->SetScreenMode( kModes[static_cast<core::usize>( values.mWindowMode )] );
        }

        if ( values.mWindowMode == GameWindowMode::eWindowed && ( !sApplied.mValid || sApplied.mWidth != values.mWidth || sApplied.mHeight != values.mHeight ) ) {
            sWindow->SetWidth( values.mWidth );
            sWindow->SetHeight( values.mHeight );
        }

#if MIKOTO_MODULE_RENDERER
        if ( !sApplied.mValid || sApplied.mVSync != values.mVSync ) {
            if ( auto *render{ renderer::RenderSystem::GetPtr() } ) {
                if ( auto *context{ render->GetContext() } ) {
                    context->SetPresentMode( values.mVSync ? renderer::rhi::PresentMode::eVSync : renderer::rhi::PresentMode::eLowLatency );
                }
            }
        }
#endif

        sApplied = { .mMode = values.mWindowMode, .mWidth = values.mWidth, .mHeight = values.mHeight, .mVSync = values.mVSync, .mValid = true };
    }

    auto GameSettings::WaitForFrameCap() -> void {
        using Clock = std::chrono::steady_clock;

        if ( sValues.mFrameCap <= 0 ) {
            sFrameEnd = Clock::now();
            return;
        }

        const auto period{ std::chrono::duration_cast<Clock::duration>( std::chrono::duration<core::f64>{ 1.0 / sValues.mFrameCap } ) };
        const auto target{ sFrameEnd + period };
        auto now{ Clock::now() };

        if ( target > now + kSpinMargin ) {
            std::this_thread::sleep_until( target - kSpinMargin );
        }

        while ( ( now = Clock::now() ) < target ) {
            std::this_thread::yield();
        }

        // A frame that ran long starts the next period now rather than rushing to catch up.
        sFrameEnd = now - target > period ? now : target;
    }

    auto GameSettings::GetResolutions() -> eastl::span<const GameResolution> {
        return { kResolutions.data(), kResolutions.size() };
    }

}// namespace mikoto::scripting
