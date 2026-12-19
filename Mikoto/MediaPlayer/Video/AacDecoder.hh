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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_AAC_DECODER_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_AAC_DECODER_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <MediaPlayer/Video/VideoAudioStream.hh>

// fdk-aac's decoder instance; its header stays inside AacDecoder.cc.
struct AAC_DECODER_INSTANCE;

namespace mikoto::mediaplayer {

    /** Decodes a video's raw AAC track ( MP4 samples, no ADTS headers ) into float PCM with fdk-aac.
     * @details Portable and CPU-only. One decoder per playback cursor; used from one worker at a time.
     */
    class AacDecoder final : public core::INonCopyable {
    public:
        /** @throws core::RuntimeException If fdk-aac rejects the track's AudioSpecificConfig. */
        explicit AacDecoder( const AudioTrackInfo &track );
        ~AacDecoder();

        /** @return The PCM blocks this packet completes, stamped from the packet's presentation time. */
        auto Decode( const EncodedPacket &packet ) -> eastl::vector<PcmBlock>;
        /** @return Nothing: raw AAC holds no frames back, so the end of the track needs no flush. */
        auto Drain() -> eastl::vector<PcmBlock>;

    private:
        AudioTrackInfo mTrack{};
        ::AAC_DECODER_INSTANCE *mDecoder{};
        eastl::vector<core::i16> mOutput{};
    };
}

#endif
