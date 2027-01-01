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

#ifndef MIKOTO_AUDIO_AUDIO_SETTINGS_HH
#define MIKOTO_AUDIO_AUDIO_SETTINGS_HH

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::audio {
    /**
     * Distance attenuation model used by spatialized sources.
     */
    enum class Attenuation {
        /**
         * Disables distance attenuation.
         */
        eNone,

        /**
         * Applies inverse-distance attenuation.
         */
        eInverse,

        /**
         * Applies linear distance attenuation.
         */
        eLinear,

        /**
         * Applies exponential distance attenuation.
         */
        eExponential
    };

    /**
     * Playback, spatialization, and attenuation parameters for an AudioSource.
     */
    enum class CurveInterpolation { 
        eLinear, 
        eSmooth 
    };

    /** How loud a source is over distance, drawn by hand in place of a rolloff formula. */
    struct DistanceCurve {
        static constexpr core::u32 kMaxPoints{ 8 };
        eastl::array<core::float2, kMaxPoints> mPoints{
            core::float2{ 0, 1 },
            core::float2{ 1, 1 }
        };

        core::u32 mCount{ 2 };
        bool mEnabled{};

        CurveInterpolation mInterpolation{ CurveInterpolation::eSmooth };

        auto Sanitize() -> void;

        /** The volume at a distance in meters. */
        MKT_NODISCARD auto Evaluate( core::f32 distance ) const -> core::f32;
    };

    /** What a source can change over distance. */
    enum class DistanceParameter {
        eVolume,
        eSpatialBlend,
        eSpread,
        eLowPass,
        eReverb,
        eCount
    };

    /** How a source plays. Distances are in meters. */
    struct SourceSettings {
        core::f32 mPan{};
        /** Normalized distance (0..max distance) and value (0..1). */
        eastl::array<DistanceCurve, static_cast<size_t>( DistanceParameter::eCount )> mCurves{
            DistanceCurve{}, DistanceCurve{},
            DistanceCurve{ .mPoints = { core::float2{ 0, 0 }, core::float2{ 1, 0 } } },
            DistanceCurve{},
            DistanceCurve{ .mPoints = { core::float2{ 0, 0 }, core::float2{ 1, 0 } } }
        };

        /**
         * Linear source gain.
         */
        core::f32 mVolume{ 1.0f };

        /**
         * Playback frequency multiplier.
         */
        core::f32 mPitch{ 1.0f };

        /**
         * Doppler scaling multiplier.
         */
        core::f32 mDoppler{ 1.0f };

        /**
         * Distance at which attenuation begins.
         */
        core::f32 mMinDistance{ 1.0f };

        /**
         * Upper distance limit used by the selected attenuation model.
         *
         * This does not necessarily silence the source beyond this distance.
         */
        core::f32 mMaxDistance{ 100.0f };

        /**
         * Strength of the selected attenuation model.
         */
        core::f32 mRolloff{ 1.0f };

        /**
         * Suppresses source output while retaining playback state.
         */
        bool mMuted{};

        /**
         * Restarts playback when the clip reaches its end.
         */
        bool mLooping{};

        /**
         * Enables listener-relative spatial processing.
         */
        bool mSpatialized{};

        /**
         * Distance attenuation model.
         */
        Attenuation mAttenuation{ Attenuation::eInverse };

        /**
         * The volume a listener hears at a distance in meters, before mixers: the source's own,
         * faded by its distance model or by the curve drawn in its place.
         */
        MKT_NODISCARD auto GetGain( core::f32 distance ) const -> core::f32;
    };

}// namespace mikoto::audio

#endif// MIKOTO_AUDIO_AUDIO_SETTINGS_HH