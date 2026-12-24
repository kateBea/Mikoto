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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_AAC_ENCODER_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_AAC_ENCODER_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <fdk-aac/aacenc_lib.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::mediaplayer {

    /** Encodes interleaved float samples into raw AAC-LC frames, as MP4 stores them, with fdk-aac. */
    class AacEncoder final : public core::INonCopyable {
    public:
        using Frame = eastl::vector<core::ubyte>;

    public:
        /** @throws core::RuntimeException If fdk-aac takes no such sound. */
        AacEncoder( core::u32 sampleRate, core::u32 channels );

        /** The frames @p samples complete; the rest waits for the next call. */
        MKT_NODISCARD auto Encode( eastl::span<const core::f32> samples ) -> eastl::vector<Frame>;

        /** The frames that are left at the end. */
        MKT_NODISCARD auto Finish() -> eastl::vector<Frame>;

        /** Samples of each channel in a frame. */
        MKT_NODISCARD auto GetFrameLength() const -> core::u32;

        /** The track's AudioSpecificConfig. */
        MKT_NODISCARD auto GetConfiguration() const -> eastl::span<const core::ubyte>;

        ~AacEncoder();

    private:
        // [Internal usage]
        /** Hands over @p sampleCount samples of mPending; none asks for what the encoder still holds.
         * @return Whether a frame came out. */
        auto EncodeFrame( core::usize sampleCount, eastl::vector<Frame> &frames ) -> bool;

    private:
        ::AACENCODER *mEncoder{};
        ::AACENC_InfoStruct mInfo{};
        core::u32 mChannels{};

        // Samples not encoded yet, and those left to skip: the encoder plays everything this much late.
        eastl::vector<::INT_PCM> mPending{};
        core::usize mSkip{};
    };
}// namespace mikoto::mediaplayer

#endif// MIKOTO_MEDIAPLAYER_VIDEO_AAC_ENCODER_HH
