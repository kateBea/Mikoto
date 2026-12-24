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

#include <Audio/AudioClip.hh>
#include <Audio/AudioSettings.hh>
#include <Audio/AudioSource.hh>

#include <Core/Core.hh>
#include <Core/Serializer.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::scene {

    /** The world's master volume. */
    class AudioMixerComponent {
    public:
        auto SetMute( bool mute ) -> void;
        auto SetVolume( core::f32 volume ) -> void;

        MKT_NODISCARD auto IsMuted() const -> bool;
        MKT_NODISCARD auto GetVolume() const -> core::f32;

    private:
        core::f32 mVolume{ 1 };
        bool mIsMuted{};
    };

    /** A group of sounds with a volume of its own. */
    struct AudioMixerGroupComponent {
        core::u64 mMixerID{};
        core::u64 mOutputID{};
        float mVolume{ 1 };
        bool mMuted{};
    };

    /** A sound an actor plays: its clip, settings and output. AudioVoice plays it. The revision
     * changes with the settings. */
    class AudioSourceComponent : public core::RevisionTracked {
    public:
        AudioSourceComponent() = default;
        explicit AudioSourceComponent( const filesystem::Path &path );

        auto SetClip( const audio::AudioHandle &clip ) -> void;
        auto SetSettings( const audio::SourceSettings &settings ) -> void;

        MKT_NODISCARD auto GetClip() const -> audio::AudioHandle;
        MKT_NODISCARD auto GetSettings() const -> const audio::SourceSettings &;

    public:
        core::u64 mOutputID{};

    private:
        audio::AudioHandle mClip{};
        audio::SourceSettings mSettings{};
    };

    /** The ears of the scene, where the actor stands. AudioListenerSlot holds the device's side. */
    class AudioListenerComponent {
    public:
        auto SetEnabled( bool value ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool;

    private:
        bool mEnabled{ true };
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_AUDIO_COMPONENTS_HH
