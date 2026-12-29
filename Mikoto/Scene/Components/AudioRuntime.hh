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

#ifndef MIKOTO_SCENE_COMPONENTS_AUDIO_RUNTIME_HH
#define MIKOTO_SCENE_COMPONENTS_AUDIO_RUNTIME_HH

// The audio device's side of the audio components. Runtime state is a component of its own on the
// same entity: AudioSystem makes it, it goes with the component it serves ( World ), and it is never
// saved or copied. Actor::GetOrEmplace reaches it.

#include <EASTL/shared_ptr.h>

#include <Audio/AudioDevice.hh>
#include <Audio/AudioListener.hh>
#include <Audio/AudioMixer.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Components/AudioComponents.hh>

namespace mikoto::scene {

    /** The voice an AudioSourceComponent plays through. */
    class AudioVoice {
    public:
        AudioVoice() = default;

        AudioVoice( const AudioVoice & ) = delete;
        AudioVoice( AudioVoice &&other ) noexcept;

        auto operator=( const AudioVoice & ) -> AudioVoice & = delete;
        auto operator=( AudioVoice &&other ) noexcept -> AudioVoice &;

        /** Follows the component's clip and settings, and gives the voice: empty without a clip. */
        auto Follow( const AudioSourceComponent &component ) -> audio::AudioSourceHandle;

        /** For a source that plays by itself: turning it on plays its sound, turning it off stops it. */
        auto SetRunning( bool isRunning ) -> void;

        /** The voice as last followed. */
        MKT_NODISCARD auto GetSource() const -> audio::AudioSourceHandle;

        ~AudioVoice();

    private:
        audio::AudioHandle mClip{};
        audio::AudioSourceHandle mSource{};
        core::u64 mRevision{};// of the component's settings
        bool mIsRunning{};
    };

    /** The native buses of an AudioMixerComponent. */
    class AudioMixerBuses {
    public:
        /** The mixer, made once the device is ready; null before. */
        MKT_NODISCARD auto GetMixer( audio::AudioDevice *device ) -> audio::AudioMixer *;

    private:
        eastl::shared_ptr<audio::AudioMixer> mMixer{};
    };

    /** The device's listener slot of an AudioListenerComponent, taken on construction. */
    class AudioListenerSlot {
    public:
        explicit AudioListenerSlot( const core::float3 &position );

        AudioListenerSlot( const AudioListenerSlot & ) = delete;
        AudioListenerSlot( AudioListenerSlot &&other ) noexcept;

        auto operator=( const AudioListenerSlot & ) -> AudioListenerSlot & = delete;
        auto operator=( AudioListenerSlot &&other ) noexcept -> AudioListenerSlot &;

        /** Null when the device had no slot left. */
        MKT_NODISCARD auto GetListener() const -> audio::AudioListener *;

        ~AudioListenerSlot();

    private:
        audio::AudioListener *mListener{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_AUDIO_RUNTIME_HH
