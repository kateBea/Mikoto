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

#ifndef MIKOTO_EDITOR_PANELS_AUDIO_PANEL_HH
#define MIKOTO_EDITOR_PANELS_AUDIO_PANEL_HH

#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Audio/AudioDevice.hh>
#include <Audio/AudioListener.hh>
#include <Audio/AudioSource.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Application/SoundViews.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Audio panel is made with. */
    struct AudioPanelCreateInfo {
        EditorState *mState{};
        eastl::string mGroup{ "Audio" };
        bool mIsToggleable{ true };
    };

    /**
     * Plays a sound file on its own: its waveform, how it sounds from a place, and what its curves do. It has its own
     * audio device and listener, so nothing here changes the scene until the sound is added to it.
     */
    class AudioPanel final : public Panel {
    public:
        explicit AudioPanel( const AudioPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

        ~AudioPanel() override;

    private:
        // [Internal usage]
        auto ClearClip() -> void;
        auto LoadClip( const filesystem::Path &path ) -> void;
        auto AddToScene() const -> void;
        auto ApplyPose() -> void;

        auto DrawClip() -> void;
        auto DrawMap() -> void;
        auto DrawPose() -> void;

        // Whether a setting of the source was edited.
        auto DrawPlayback() -> bool;
        auto DrawSettings() -> bool;

        MKT_NODISCARD auto GetDistance() const -> core::f32;

    private:
        EditorState *mState{};

        filesystem::Path mPath{};
        eastl::string mError{};
        core::u64 mFileSize{};
        WaveformView mWaveform{};

        // The device goes last: the listener and the source need it.
        eastl::unique_ptr<audio::AudioDevice> mDevice{};
        eastl::unique_ptr<audio::AudioListener> mListener{};
        audio::AudioSourceHandle mSource{};
        audio::SourceSettings mSettings{};

        // Where both are, in meters and meters per second.
        core::float3 mSourcePosition{ 0.0f, 0.0f, -3.0f };
        core::float3 mSourceVelocity{};
        core::float3 mListenerPosition{};
        core::float3 mListenerVelocity{};
        core::float2 mListenerAngles{}; /**< turned by and looking up by, in degrees */
        core::f32 mMapRadius{ 5.0f };
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_PANELS_AUDIO_PANEL_HH
