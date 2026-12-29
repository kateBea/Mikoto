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

#ifndef MIKOTO_EDITOR_APPLICATION_AUDIO_WIDGETS_HH
#define MIKOTO_EDITOR_APPLICATION_AUDIO_WIDGETS_HH

#include <EASTL/string.h>

#include <imgui.h>

#include <Audio/AudioSource.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Actor.hh>

#include <Application/SettingsForm.hh>

// What the audio panels and the Inspector's audio parts have in common. Volumes show as decibels: 0 dB is the sound as it
// is, and 6 dB less is half of it.

namespace mikoto::editor {
    struct EditorState;

    /** From the quietest that a fader has to a little louder than the sound is. */
    inline constexpr core::f32 kQuietestDecibels{ -60.0f };
    inline constexpr core::f32 kLoudestDecibels{ 12.0f };

    /** The quietest one for silence. */
    MKT_NODISCARD auto GetDecibels( core::f32 gain ) -> core::f32;

    /** "-6.0 dB", or that it is silent. */
    MKT_NODISCARD auto FormatDecibels( core::f32 gain ) -> eastl::string;

    /** A slider as wide as the next item. Louder ones than it reaches can be typed in. */
    auto DrawVolume( core::cstr id, core::f32 &gain ) -> bool;

    /** The same as a number to drag, where a slider's handle would lie over it. */
    auto DrawVolumeNumber( core::cstr id, core::f32 &gain ) -> bool;

    /** The slider as a row of a form, with the sound as it is for the standard. */
    auto DrawVolumeRow( SettingsForm &form, core::cstr key, core::f32 &gain, core::cstr helpKey = nullptr ) -> bool;

    /** An upright one with its scale, without a number. A double click brings back the sound as it is. */
    auto DrawFader( core::cstr id, core::f32 &gain, const ImVec2 &size ) -> bool;

    /** The left and the right side of @p levels in a rectangle on the screen, along its longer side. It has a fader's scale. */
    auto DrawLevels( const ImVec2 &minimum, const ImVec2 &maximum, const core::float2 &levels ) -> void;

    /** A small letter that is lit in @p color while it is on. */
    auto DrawLetterSwitch( core::cstr letter, core::cstr helpKey, bool &value, const ImVec4 &color, const ImVec2 &size ) -> bool;

    /** Play or pause, and stop. A missing source leaves them grey. */
    auto DrawTransport( audio::AudioSource *source, const ImVec2 &buttonSize ) -> void;

    /** Where a sound may go. */
    struct AudioRoute {
        core::u64 mMixer{};     /**< only to this mixer and its groups; to any without one */
        core::u64 mSelf{};      /**< the group that is sent, which mustn't come back to itself */
        bool mOnlyMixers{};
    };

    /**
     * A list of the mixers and groups of the scene, as wide as the next item. One can be dropped on it, too.
     * @param output The actor it goes to; 0 for the mixer itself or, without a mixer, for the device.
     */
    auto DrawAudioRoute( EditorState &state, core::cstr id, const AudioRoute &route, core::u64 &output ) -> bool;

    /** Adds a group to a mixer. Without one it goes to the first mixer of the scene, which is made if needed. */
    auto CreateAudioGroup( EditorState &state, core::u64 mixer = 0 ) -> void;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_AUDIO_WIDGETS_HH
