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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_PLAYBACK_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_PLAYBACK_HH

#include <EASTL/deque.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/unique_ptr.h>

#include <Assets/AssetVideo.hh>

#include <MediaPlayer/Video/AacDecoder.hh>
#include <MediaPlayer/Video/H264Parser.hh>
#include <MediaPlayer/Video/VideoAudioStream.hh>

namespace mikoto::audio {
    class AudioDevice;
}

namespace mikoto::mediaplayer {

    /** What to play, and how. */
    struct VideoPlaybackDescription {
        /** A clip opened directly, for example with VideoClip::Open, with no asset registry. */
        core::Ref<asset::VideoClip> mClip{};
        /** Or a clip loading through the asset registry; used when mClip is empty. */
        asset::AssetHandle<asset::VideoClip> mAsset{};
        PlaybackSettings mSettings{};
        /** Device the soundtrack plays on; none plays the video silently. */
        audio::AudioDevice *mAudioDevice{};
        /** Editor previews hold a silent poster frame until they are explicitly played. */
        bool mPreview{};
    };

    /** One media cursor over a clip: the clock, the parsed pictures waiting to be decoded and the
     * soundtrack. It owns its single background job ( parsing and AAC decoding on a worker ),
     * so it needs no central service; its owner calls Update once per frame.
     * The soundtrack, while it plays, is the master clock: the video follows the audio
     * frames consumed by the device. Without audio, or once it ends, frame time drives the clock.
     */
    class VideoPlayback final : public core::ReferenceCounted<VideoPlayback> {
    public:
        explicit VideoPlayback( VideoPlaybackDescription description );

        /** Advances the clock, collects the finished job and schedules the next one. */
        auto Update( core::f64 timeStep ) -> void;

        auto SetPosition( core::float3 position ) -> void;
        auto SetFailure( eastl::string_view error ) -> void;
        auto SetSettings( const PlaybackSettings &settings ) -> void;

        /** Goes on from where it is, or from the start when the video had ended. */
        auto Play() -> void;

        /** Goes back to the start and shows the first picture. */
        auto Stop() -> void;

        /** Keeps the current picture and its place. */
        auto Pause() -> void;

        /** Drops the picture that was just shown. */
        auto ConsumePicture() -> void;

        /** Jumps to a time. The picture follows once it is decoded. */
        auto Seek( core::f64 seconds ) -> void;

        MKT_NODISCARD auto GetState() const -> PlaybackState;
        MKT_NODISCARD auto GetTimeSeconds() const -> core::f64;
        MKT_NODISCARD auto GetError() const -> const eastl::string &;
        MKT_NODISCARD auto GetClip() const -> core::Ref<asset::VideoClip>;
        MKT_NODISCARD auto GetSettings() const -> const PlaybackSettings &;
        MKT_NODISCARD auto GetPicture() const -> core::Ref<H264Picture>;
        MKT_NODISCARD auto GetEpoch() const -> core::u64;
        MKT_NODISCARD auto GetPreviewSample() const -> core::u64;
        /** Editor ownership stays stable while Inspector controls play or seek the clip. */
        MKT_NODISCARD auto IsPreview() const -> bool;
        /** Whether decoding and presentation stop after the first displayable frame. */
        MKT_NODISCARD auto IsPosterFrameOnly() const -> bool;

        ~VideoPlayback() override;

    private:
        // [Internal types]
        struct Job;

    private:
        // [Internal usage]
        auto CollectJob() -> void;
        auto ScheduleJob() -> void;
        auto Reset( core::f64 seconds ) -> void;

        /** The speed setting, kept within what the sound can be resampled to. */
        MKT_NODISCARD auto GetSpeed() const -> core::f64;

    private:
        // The clip and how it plays.
        core::Ref<asset::VideoClip> mClip{};
        asset::AssetHandle<asset::VideoClip> mAsset{};
        PlaybackSettings mSettings{};

        audio::AudioDevice *mAudioDevice{};

        PlaybackState mState{ PlaybackState::eLoading };
        eastl::string mError{};

        // Decoding, on workers.
        eastl::shared_ptr<H264Parser> mParser{};
        eastl::unique_ptr<VideoAudioStream> mAudio{};
        eastl::shared_ptr<AacDecoder> mAudioDecoder{};

        // Decoded pictures and sound waiting for their time.
        eastl::deque<core::Ref<H264Picture>> mPictures{};
        eastl::deque<PcmBlock> mPendingPcm{};
        // The job in flight, shared with its worker. Dropping it ( a seek, or destruction )
        // abandons the job: the worker finishes into its own copy and nobody waits.
        eastl::shared_ptr<Job> mJob{};

        core::float3 mPosition{};

        // Playback position.
        core::u64 mEpoch{};
        core::f64 mTimeSeconds{};
        core::u64 mPreviewSample{};

        // Next samples to decode.
        core::u64 mNextVideoSample{};
        core::u64 mNextAudioSample{};
        // The sound track in use, resolved from the settings when the cursors were last built.
        core::u32 mAudioTrack{};

        // Requests.
        eastl::optional<core::f64> mSeekTime{};
        bool mPreview{};
        bool mPosterFrameOnly{};

        bool mVideoEnded{};
        bool mAudioEnded{};
        bool mStartedAudio{};
    };

    using VideoPlaybackHandle = core::Ref<VideoPlayback>;
}// namespace mikoto::mediaplayer

#endif
