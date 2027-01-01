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

#ifndef MIKOTO_AUDIO_AUDIO_METERS_HH
#define MIKOTO_AUDIO_AUDIO_METERS_HH

#include <atomic>

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

// What the audio thread measures. It writes without
// waiting, and any other thread may read at any time.

namespace mikoto::audio {

    // What the mixer runs at, in frames a second.
    inline constexpr core::u32 kSampleRate{ 48000 };

    // How loud something is, on the left and on the right,
    // a peak that falls off slowly, so the eye can follow it.
    class LevelMeter final {
    public:
        /**
         * @param samples Interleaved stereo.
         * @param time When they play, in frames of the mixer.
         */
        auto Measure( const core::f32 *samples, core::u32 frames, core::u64 time ) -> void;

        /** 1 is the loudest that plays without distortion. */
        MKT_NODISCARD auto Read( core::u64 time ) const -> core::float2;

    private:
        eastl::array<std::atomic<core::f32>, 2> mPeaks{};
        std::atomic<core::u64> mTime{};
    };

    // The share of the time that a part of the mix takes,
    // 1 would be all of it, with sound cutting out. */
    class LoadMeter final {
    public:
        auto Measure( core::f64 seconds, core::u32 frames ) -> void;

        MKT_NODISCARD auto Read() const -> core::f32;

    private:
        std::atomic<core::f32> mShare{};
    };

}// namespace mikoto::audio

#endif// MIKOTO_AUDIO_AUDIO_METERS_HH
