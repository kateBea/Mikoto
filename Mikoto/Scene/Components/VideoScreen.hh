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

#ifndef MIKOTO_SCENE_COMPONENTS_VIDEO_SCREEN_HH
#define MIKOTO_SCENE_COMPONENTS_VIDEO_SCREEN_HH

#include <EASTL/optional.h>

#include <Assets/AssetRegistryService.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/VideoMaterial.hh>

#include <MediaPlayer/Video/VideoPlayer.hh>

#include <Scene/Components/RenderingComponents.hh>

namespace mikoto::scene {

    /**
     * What a VideoComponent plays: its playback, pictures and the material in use. Runtime state, a
     * component of its own on the same entity ( as in AudioRuntime.hh ), made and advanced by
     * VideoWorldSystem.
     */
    class VideoScreen {
    public:
        /** Follows the component and advances the playback, making it while the actor is active. */
        auto Update( const VideoComponent &video, core::f64 timeStep, bool preview, bool active, const core::float3 &position ) -> void;

        /** Loads the component's material file when it changed; Update does it too. */
        auto FollowMaterial( const VideoComponent &video ) -> void;

        auto ReleasePlayback() -> void;
        auto ClearMaterialOverride() -> void;

        /** This screen's own copy of the video material, made on first use ( scripts change it at
         * runtime ). Not saved; another material file or ClearMaterialOverride drops it. */
        MKT_NODISCARD auto EditMaterial() -> material::VideoMaterialDescription &;

        MKT_NODISCARD auto GetPlayback() const -> mediaplayer::VideoPlaybackHandle;
        MKT_NODISCARD auto GetPlayer() const -> mediaplayer::VideoPlayerHandle;

        /** 0 shows the off state, 1 the picture; eases over the material's fade time. */
        MKT_NODISCARD auto GetFade() const -> core::f32;

        /** The video material in use: this screen's override, else the material file's settings ( with
         * its graph applied ) when it loads, else the default. */
        MKT_NODISCARD auto GetMaterial() const -> const material::VideoMaterialDescription &;

        /** The loaded material file, shared by every screen using it; editing it changes them all. */
        MKT_NODISCARD auto GetMaterialResource() const -> material::VideoMaterialHandle;

    private:
        mediaplayer::VideoPlaybackHandle mPlayback{};
        mediaplayer::VideoPlayerHandle mPlayer{};
        core::f32 mFade{};

        // What the playback was made with.
        core::u64 mClipID{};
        core::u64 mRevision{};

        eastl::optional<material::VideoMaterialDescription> mMaterialOverride{};

        // The material file in use, loaded through the registry and shared like any material.
        asset::AssetHandle<asset::Material> mMaterialRequest{};
        material::VideoMaterialHandle mMaterial{};
        filesystem::Path mMaterialAsset{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_VIDEO_SCREEN_HH
