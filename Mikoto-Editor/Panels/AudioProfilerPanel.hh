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

#ifndef MIKOTO_PANELS_AUDIO_PROFILER_PANEL_HH
#define MIKOTO_PANELS_AUDIO_PROFILER_PANEL_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Audio/AudioSource.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Application/SoundViews.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Audio Profiler panel is made with. */
    struct AudioProfilerPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Which sounds play, how loud each of them arrives and why, and what they cost. It looks back over the last seconds. */
    class AudioProfilerPanel final : public Panel {
    public:
        explicit AudioProfilerPanel( const AudioProfilerPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]
        static constexpr core::usize kPieces{ 90 };

        /** The loudest or the highest of each piece of time, the oldest one first. */
        using History = eastl::array<core::f32, kPieces>;

        /** A sound on its way to the ears. Every step makes it louder or quieter. */
        struct LoudnessStep {
            eastl::string mName{};
            core::f32 mGain{ 1.0f };
        };

        /** What is known of a source. */
        struct Track {
            core::u64 mActorID{};
            eastl::string mName{};
            eastl::string mRoute{}; /**< the group it goes to */

            bool mIsPlaying{};
            bool mIsPaused{};
            bool mIsMuted{};
            bool mIsSpatial{};

            core::f32 mProgress{}; /**< in seconds */
            core::f32 mDuration{};
            core::f32 mDistance{}; /**< in meters, for one with a place */
            core::f32 mHeard{};    /**< a gain, behind all steps */
            core::f32 mLoad{};     /**< its share of the audio thread's time */

            eastl::vector<LoudnessStep> mSteps{};
            History mLevels{};
        };

    private:
        // [Internal usage]
        auto Clear() -> void;
        auto Record( core::f32 timeStep ) -> void;
        auto MeasureTrack( Track &track, const scene::World &world, entt::entity entity, const audio::AudioSource &source ) const -> void;

        auto DrawFacts() -> void;
        auto DrawTracks() -> void;
        auto DrawTrack( const Track &track, core::usize index ) -> void;
        auto DrawDetails() -> void;
        auto DrawSteps( const Track &track ) const -> void;

        auto SaveReport( const filesystem::Path &path ) const -> bool;

        MKT_NODISCARD auto FindSelected() const -> const Track *;

    private:
        EditorState *mState{};
        const scene::World *mWorld{}; /**< the one that was recorded; only compared */

        eastl::vector<Track> mTracks{};
        eastl::vector<MapSound> mMapSounds{};
        History mLoads{};
        History mPeaks{};
        core::u64 mClipMemory{};

        core::f32 mPieceTime{}; /**< how much of the last piece has passed */
        core::u64 mSelected{};
        bool mIsPaused{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_AUDIO_PROFILER_PANEL_HH
