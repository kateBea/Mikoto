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

#ifndef MIKOTO_SCENE_COMPONENTS_AUDIO_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_AUDIO_COMPONENTS_HH

#include <array>
#include <string>

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>
#include <glm/gtx/quaternion.hpp>

#include <Audio/AudioDevice.hh>
#include <Audio/AudioListener.hh>
#include <Audio/AudioMixer.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    class AudioMixerComponent {
    public:
        AudioMixerComponent() = default;

        AudioMixerComponent( const AudioMixerComponent &other );
        AudioMixerComponent( AudioMixerComponent && ) = default;

        auto operator=( AudioMixerComponent && ) -> AudioMixerComponent & = default;
        auto operator=( const AudioMixerComponent &other ) -> AudioMixerComponent &;

        auto SetMute( bool mute ) -> void;
        auto SetVolume( core::f32 volume ) -> void;

        MKT_NODISCARD auto GetMixer( audio::AudioDevice *device ) -> audio::AudioMixer *;

        MKT_NODISCARD auto IsMuted() const -> bool;
        MKT_NODISCARD auto GetVolume() const -> core::f32;

    private:
        core::f32 mVolume{ 1 };
        eastl::shared_ptr<audio::AudioMixer> mRuntime{};

        bool mIsMuted{};
    };

    struct AudioMixerGroupComponent {
        core::u64 mMixerID{};
        core::u64 mOutputID{};
        float mVolume{ 1 };
        bool mMuted{};
    };

    class AudioSourceComponent {
    public:
        AudioSourceComponent() = default;
        explicit AudioSourceComponent( const filesystem::Path &path );

        AudioSourceComponent( const AudioSourceComponent &other );
        AudioSourceComponent( AudioSourceComponent &&other ) = default;

        auto operator=( const AudioSourceComponent &other ) -> AudioSourceComponent &;
        auto operator=( AudioSourceComponent &&other ) noexcept -> AudioSourceComponent &;

        auto SetClip( const audio::AudioHandle &clip ) -> void;
        auto SetSettings( audio::SourceSettings settings ) -> void;

        MKT_NODISCARD auto GetSettings() const -> const audio::SourceSettings &;

        MKT_NODISCARD auto GetClip() const -> audio::AudioHandle;
        MKT_NODISCARD auto GetSource() const -> audio::AudioSourceHandle;

        ~AudioSourceComponent();

    public:
        core::u64 mOutputID{};

    private:
        audio::AudioHandle mClip{};
        audio::AudioSourceHandle mAudioSource{};
        audio::SourceSettings mSettings{};
    };

    class AudioListenerComponent {
    public:
        explicit AudioListenerComponent() = default;

        AudioListenerComponent( const AudioListenerComponent &other );
        AudioListenerComponent( AudioListenerComponent &&other ) = default;

        auto operator=( const AudioListenerComponent &other ) -> AudioListenerComponent &;
        auto operator=( AudioListenerComponent &&other ) -> AudioListenerComponent & = default;

        auto SetListener( audio::AudioListener *listener ) -> void;

        auto Disable() -> void;
        auto SetEnabled( bool value ) -> void;

        MKT_NODISCARD auto IsActive() -> bool;
        MKT_NODISCARD auto IsEnabled() const -> bool;
        MKT_NODISCARD auto GetListenerPtr() const -> audio::AudioListener *;

        MKT_NODISCARD auto GetListener() -> audio::AudioListener &;
        MKT_NODISCARD auto GetListener() const -> const audio::AudioListener &;

        ~AudioListenerComponent() = default;

    private:
        audio::AudioListener *mListener{};
        bool mEnabled{ true };
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_AUDIO_COMPONENTS_HH
