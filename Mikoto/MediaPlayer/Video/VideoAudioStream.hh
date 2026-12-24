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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_AUDIO_STREAM_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_AUDIO_STREAM_HH

#include <atomic>

#include <miniaudio.h>

#include <Audio/AudioSource.hh>

#include <MediaPlayer/Types.hh>

namespace mikoto::mediaplayer {

    /** A piece of decoded sound. */
    struct PcmBlock {
        Timestamp mPresentationTime{};
        core::u32 mSampleRate{};
        core::u32 mChannels{};
        eastl::vector<float> mSamples{};
    };

    class VideoAudioStream;

    /** Lets miniaudio read from a VideoAudioStream. */
    struct VideoPcmDataSource {
        ma_data_source_base mBase{};
        VideoAudioStream *mStream{};
    };

    /** A video's sound. The video follows its clock, so that both stay together. */
    class VideoAudioStream final : public core::INonCopyable {
    public:
        /** speed is the media clock's rate; the sound's pitch follows it, so the consumed PCM keeps time. */
        VideoAudioStream( audio::AudioDevice &device, const AudioTrackInfo &track, const audio::SourceSettings &settings, core::f64 speed );

        /** Updates gain/spatial processing without replacing PCM, playback state or its clock. */
        auto SetSettings( const audio::SourceSettings &settings, core::f64 speed ) -> void;

        auto Finish() -> void;
        auto Push( const PcmBlock &block ) -> bool;

        /** Called by miniaudio; never decode, allocate or wait on the audio thread. */
        auto ReadFrames( void *output, core::u64 count, core::u64 &read ) -> ma_result;

        /** The media time leaving the speakers now: what the device consumed, less what it still buffers. */
        MKT_NODISCARD auto GetPlaybackTime() const -> eastl::optional<core::f64>;
        MKT_NODISCARD auto GetQueuedSeconds() -> core::f64;
        MKT_NODISCARD auto GetSource() -> audio::AudioSource *;

        MKT_NODISCARD auto GetChannels() const -> core::u32;
        MKT_NODISCARD auto GetSampleRate() const -> core::u32;
        MKT_NODISCARD auto GetConsumedFrames() const -> core::u64;

        ~VideoAudioStream();

    private:
        VideoPcmDataSource mDataSource{};
        ma_pcm_rb mBuffer{};
        audio::AudioSourceHandle mSource{};
        core::u32 mSampleRate{};
        core::u32 mChannels{};
        // Seconds between the engine reading PCM and the speakers playing it.
        core::f64 mOutputLatency{};

        core::f64 mSpeed{ 1.0 };

        // Shared with the audio thread.
        std::atomic<core::u64> mConsumedFrames{};
        std::atomic<core::f64> mStartTime{};
        std::atomic<bool> mAnchored{};
        std::atomic<bool> mFinished{};

        bool mBufferInitialized{};
        bool mDataSourceInitialized{};
    };
}// namespace mikoto::mediaplayer

#endif
