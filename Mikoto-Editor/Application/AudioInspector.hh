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

#ifndef MIKOTO_EDITOR_APPLICATION_AUDIO_INSPECTOR_HH
#define MIKOTO_EDITOR_APPLICATION_AUDIO_INSPECTOR_HH

#include <Assets/AssetAudioClip.hh>
#include <Assets/AssetRegistryService.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>

#include <Application/SoundViews.hh>

namespace mikoto::editor {
    struct EditorState;

    /** The Inspector's sections for sources, listeners, mixers, groups, music and echo areas. */
    class AudioInspector {
    public:
        /** Gives a source the clip that was chosen for it once it is loaded. Every frame. */
        auto Update( EditorState &state ) -> void;

        auto DrawSource( EditorState &state, scene::Actor &actor ) -> void;

        static auto DrawListener( EditorState &state, scene::Actor &actor ) -> void;
        static auto DrawMixer( EditorState &state, scene::Actor &actor ) -> void;
        static auto DrawGroup( EditorState &state, scene::Actor &actor ) -> void;
        static auto DrawMusic( const EditorState &state, scene::Actor &actor ) -> void;
        static auto DrawEchoArea( scene::EchoAreaComponent &area ) -> void;

    private:
        // [Internal types]

        /** A clip on its way to a source, which may be gone by then. */
        struct PendingClip {
            asset::AssetHandle<asset::AudioClip> mClip{};
            const scene::World *mWorld{};
            core::u64 mActorID{};
        };

    private:
        // [Internal usage]
        auto ChooseClip( const EditorState &state, core::u64 actorID ) -> void;
        auto DrawClip( const EditorState &state, scene::Actor &actor ) -> void;

    private:
        PendingClip mPending{};
        WaveformView mWaveform{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_AUDIO_INSPECTOR_HH
