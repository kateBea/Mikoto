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

#ifndef MIKOTO_SCENE_COMPONENTS_MUSIC_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_MUSIC_COMPONENT_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class AudioVoice;

    /** How a new mood of the music begins. */
    enum class MusicChange : core::u8 {
        eTogether,  /**< all moods play all the time, and only one is heard: a change keeps the beat */
        eFromStart, /**< it begins anew */
        eGoesOn     /**< it goes on where it stopped the last time */
    };

    /**
     * Music with moods, such as calm and fight. Each actor below it with a sound is one, by its name, and only one of
     * them is heard at a time.
     */
    struct MusicComponent {
        /** The mood it starts with; empty for silence. */
        eastl::string mMood{};
        /** How long it takes from one mood to the next. */
        core::f32 mFadeSeconds{ 2.0f };
        MusicChange mChange{ MusicChange::eTogether };
    };

    /** What a MusicComponent plays. Runtime state: the audio system moves it. */
    class MusicPlayer final {
    public:
        /** @param mood Empty for silence. @param seconds How long it takes; empty for the component's time. */
        auto SetMood( eastl::string_view mood, eastl::optional<core::f32> seconds = {} ) -> void;

        /** Once in each frame, before its sounds. @param frame Where the audio device is, and how many frames it plays in a second. */
        auto Advance( const MusicComponent &music, bool isRunning, core::f32 seconds, core::u64 frame, core::u32 sampleRate ) -> void;

        /** Lets a sound below it play, fade or stop. */
        auto Conduct( AudioVoice &voice, core::u64 actor, eastl::string_view mood, bool isActive ) -> void;

        /** Empty for silence, and before it runs unless a script chose one. */
        MKT_NODISCARD auto GetMood() const -> const eastl::string &;
        MKT_NODISCARD auto IsRunning() const -> bool;

    private:
        // [Internal types]
        struct Track {
            core::f32 mGain{};
            bool mIsStarted{};
        };

    private:
        // [Internal usage]
        auto Start( AudioVoice &voice, Track &track, bool isWanted ) -> void;
        auto Stop( AudioVoice &voice, Track &track, bool isWanted ) -> void;

    private:
        eastl::optional<eastl::string> mMood{};
        eastl::optional<core::f32> mOwnSeconds{};
        ankerl::unordered_dense::map<core::u64, Track> mTracks{};

        MusicChange mChange{};
        core::f32 mStep{ 1.0f };
        core::u64 mFirstFrame{};
        core::u64 mFrame{};
        core::u32 mSampleRate{};
        bool mIsRunning{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_MUSIC_COMPONENT_HH
