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

#ifndef MIKOTO_AUDIO_WAVEFORM_HH
#define MIKOTO_AUDIO_WAVEFORM_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::audio {

    // What a sound file looks like, and what is in it.
    struct Waveform {
        // The lowest and the highest sample of 
        // each piece, from -1 to 1. All pieces are as long.
        eastl::vector<core::float2> mRanges{};

        // The same of the left and the right side alone,
        // empty for a sound with one channel.
        eastl::array<eastl::vector<core::float2>, 2> mSides{};

        core::f32 mPeak{}; /**< the farthest any sample is from zero */
        core::f32 mSeconds{};
        core::u32 mChannels{};
        core::u32 mSampleRate{};
    };

    /**
     * Reads a whole sound file, so it belongs on a worker. It needs no audio device.
     * @param pieces At most as many ranges; a very short file has fewer.
     * @throws core::RuntimeException If the file can't be read or has no sound.
     */
    MKT_NODISCARD auto ReadWaveform( const filesystem::Path &path, core::u32 pieces ) -> Waveform;

}// namespace mikoto::audio

#endif// MIKOTO_AUDIO_WAVEFORM_HH
