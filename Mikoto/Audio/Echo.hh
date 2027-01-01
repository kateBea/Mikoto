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

#ifndef MIKOTO_AUDIO_ECHO_HH
#define MIKOTO_AUDIO_ECHO_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::audio {

    /** How a place answers to sounds. */
    struct EchoSettings {
        /** Until it can't be heard anymore ( a thousandth of its loudness ). */
        core::f32 mSeconds{ 0.6f };
        /** How far its walls are from each other, in meters. */
        core::f32 mSize{ 6.0f };
        /** From 0, where high sounds are swallowed at once, to 1, where they last as long as low ones. */
        core::f32 mBrightness{ 0.5f };
        /** How loud it is beside the sound itself. */
        core::f32 mLevel{ 0.35f };

        MKT_NODISCARD auto operator==( const EchoSettings & ) const -> bool = default;
    };

    /** The same, with values that can be played. */
    MKT_NODISCARD auto SanitizeEcho( const EchoSettings &settings ) -> EchoSettings;

    /** Places to start from. */
    enum class EchoPreset : core::u8 {
        eRoom,
        eHall,
        eCathedral,
        eCave,
        eTunnel,
        eForest,
        eCount
    };

    MKT_NODISCARD auto GetEchoPreset( EchoPreset preset ) -> EchoSettings;

    /** A place around the listener. */
    struct EchoPlace {
        /** Not 0. It tells places apart from one time to the next. */
        core::u64 mID{};
        EchoSettings mSettings{};
        /** How much the listener is in it, from 0 to 1. */
        core::f32 mPresence{ 1.0f };

        MKT_NODISCARD auto operator==( const EchoPlace & ) const -> bool = default;
    };

    /**
     * The echo of one place, sample by sample: eight delays of different lengths that feed each other. Used on the
     * audio thread alone, apart from Prepare.
     *
     * After Jot and Chaigne, "Digital delay networks for designing artificial reverberators" ( 1991 ).
     */
    class Echo final {
    public:
        /** Gets its memory. Call it once, before all else. */
        auto Prepare( core::f32 sampleRate ) -> void;

        auto SetSettings( const EchoSettings &settings ) -> void;
        /** How much of what it is given it hears. What it has heard before goes on sounding. */
        auto SetPresence( core::f32 presence ) -> void;

        /** Adds its echo to @p output. Both are left and right in turns. */
        auto Process( const core::f32 *input, core::f32 *output, core::u32 frames ) -> void;

        /** Whether it hears nothing and nothing of it can be heard anymore. */
        MKT_NODISCARD auto IsAtRest() const -> bool;

    private:
        // [Internal types]
        static constexpr core::usize kLines{ 8 };
        static constexpr core::usize kDiffusers{ 4 };

        /** Samples on their way, in a ring. */
        struct Delay {
            eastl::vector<core::f32> mSamples{};
            core::usize mCursor{};

            auto Resize( core::usize length ) -> void;
            auto Push( core::f32 sample ) -> void;
            /** What was pushed so many samples ago, at least one. */
            MKT_NODISCARD auto Read( core::f32 samplesAgo ) const -> core::f32;
        };

        struct Line {
            Delay mDelay{};
            core::f32 mLength{};
            core::f32 mTargetLength{};
            core::f32 mGain{};
            core::f32 mDamping{};
            core::f32 mLast{};
        };

        struct Channel {
            Delay mAhead{};
            eastl::array<Delay, kDiffusers> mDiffusers{};
        };

    private:
        // [Internal usage]
        MKT_NODISCARD auto Diffuse( Channel &channel, core::f32 sample ) const -> core::f32;

    private:
        eastl::array<Line, kLines> mLines{};
        eastl::array<Channel, 2> mChannels{};

        core::f32 mSampleRate{};
        core::f32 mAhead{ 1.0f };
        core::f32 mOutputGain{};
        core::f32 mTargetPresence{};
        core::f32 mPresence{};

        core::usize mLongest{};
        core::usize mQuietFrames{};
    };
}// namespace mikoto::audio

#endif// MIKOTO_AUDIO_ECHO_HH
