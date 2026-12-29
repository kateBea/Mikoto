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

#ifndef MIKOTO_EDITOR_APPLICATION_SOUND_VIEWS_HH
#define MIKOTO_EDITOR_APPLICATION_SOUND_VIEWS_HH

#include <mutex>

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Audio/AudioListener.hh>
#include <Audio/AudioSettings.hh>
#include <Audio/AudioSource.hh>
#include <Audio/Waveform.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Scene/World.hh>

// Pictures of sounds that the audio panels and the Inspector share.

namespace mikoto::editor {

    /** How much of a sound file a view shows. */
    enum class WaveformDetail : core::u8 {
        ePicture,      /**< all channels in one */
        eSidesAndTime, /**< the left side over the right one, with marks for the time */
    };

    /** What a sound file looks like, with the place it plays at. */
    class WaveformView {
    public:
        /**
         * Fills a rectangle with the file, which is read on a worker first. Pressing it goes to that place.
         * @param source Plays the file; without one there is only the picture.
         */
        auto Draw( core::cstr id, const filesystem::Path &path, const ImVec2 &size, audio::AudioSource *source, WaveformDetail detail = WaveformDetail::ePicture ) -> void;

        /** Reads the file again the next time. */
        auto Reset() -> void;

        /** Of the file that was drawn last; empty until it is read. */
        MKT_NODISCARD auto GetWaveform() const -> const audio::Waveform &;
        MKT_NODISCARD auto GetError() const -> const eastl::string &;

    private:
        // [Internal types]

        /** Shared with the worker, which may come back after another file was asked for. */
        struct Load {
            std::mutex mMutex{};
            audio::Waveform mWaveform{};
            eastl::string mError{};
            bool mIsComplete{};
        };

    private:
        // [Internal usage]
        auto Request() -> void;
        auto TakeResult() -> void;
        auto DrawTimeMarks( const ImVec2 &minimum, const ImVec2 &maximum ) const -> void;

    private:
        filesystem::Path mPath{};
        eastl::shared_ptr<Load> mLoad{};
        audio::Waveform mWaveform{};
        eastl::string mError{};
    };

    /**
     * The bars of a waveform in a rectangle on the screen.
     * @param peak The loudest sample there is, which reaches the edges.
     * @param played How much of it has played, from 0 to 1.
     */
    auto DrawWaveformBars( eastl::span<const core::float2> ranges, core::f32 peak, const ImVec2 &minimum, const ImVec2 &maximum, core::f32 played ) -> void;

    /** "1:04.25". */
    MKT_NODISCARD auto FormatSoundTime( core::f32 seconds ) -> eastl::string;

    /** "12.4 s, stereo, 48 kHz". */
    MKT_NODISCARD auto DescribeSound( const audio::Waveform &waveform ) -> eastl::string;

    /**
     * The curves over distance of a source, one of them to edit. The picked one stays picked for as long as the window is open.
     * @param distance How far away the source is, in meters; negative without a listener.
     * @returns Whether a curve was edited.
     */
    auto DrawDistanceCurves( audio::SourceSettings &settings, core::f32 distance ) -> bool;

    /** Whether a sound has a place, and how it gets quieter over distance. @returns Whether anything was edited. */
    auto DrawSpaceSettings( audio::SourceSettings &settings ) -> bool;

    // =================================================
    // Map

    /** The same for the same place in a list, so a sound looks alike in all views of it. */
    MKT_NODISCARD auto GetSoundColor( core::usize index ) -> ImVec4;

    /** A sound on a map. */
    struct MapSound {
        core::u64 mActorID{};
        eastl::string mName{};
        core::float3 mPosition{};
        core::f32 mLevel{}; /**< how loud it is right now; 1 is the loudest without distortion */
        ImVec4 mColor{};
    };

    /** What a map shows, seen from above: X goes to the right, and Z comes down. */
    struct SoundMapInfo {
        core::float3 mCenter{};
        core::f32 mRadius{}; /**< in meters; what is farther away stays at the edge */

        core::float3 mListener{};
        core::float3 mForward{ 0.0f, 0.0f, -1.0f };

        eastl::span<const MapSound> mSounds{};
        core::u64 mSelected{}; /**< an actor */
        bool mCanMove{};       /**< the sounds and the listener */
    };

    enum class SoundMapPart : core::u8 { eNone, eListener, eSound };

    /** What was done on a map. */
    struct SoundMapAction {
        SoundMapPart mPart{};
        core::usize mSound{};
        eastl::optional<core::float3> mMovedTo{}; /**< at the height it had; without one it was pressed */
    };

    auto DrawSoundMap( core::cstr id, const ImVec2 &size, const SoundMapInfo &info ) -> SoundMapAction;

    /** One that has room for @p farthest meters, from a few round ones. */
    MKT_NODISCARD auto GetMapRadius( core::f32 farthest ) -> core::f32;

    /** The sounds of a scene that have a place, in an order that stays. Positions are relative to the world's origin. */
    MKT_NODISCARD auto CollectMapSounds( const scene::World &world ) -> eastl::vector<MapSound>;

    /** The map of a scene around one of its listeners. Pressing a sound selects its actor. @return The pressed actor, or 0. */
    auto DrawSoundsAround( core::cstr id, const ImVec2 &size, const audio::AudioListener &listener, eastl::span<const MapSound> sounds, core::u64 selected ) -> core::u64;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SOUND_VIEWS_HH
