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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_PLAYER_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_PLAYER_HH

#include <EASTL/deque.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/VideoDecoder.hh>

#include <MediaPlayer/Types.hh>
#include <MediaPlayer/Video/ScreenPicture.hh>
#include <MediaPlayer/Video/VideoBitstream.hh>
#include <MediaPlayer/Video/VideoPlayback.hh>

namespace mikoto::mediaplayer {

    /** A decoded picture, waiting for its time. */
    struct DecodedVideoFrame final : public core::ReferenceCounted<DecodedVideoFrame> {
        renderer::rhi::VideoSurfaceHandle mSurface{};
        Timestamp mPresentationTime{};
        core::u64 mGeneration{};
        core::u32 mSlot{};
        bool mRecorded{};
    };

    /** A picture for the decoder. */
    struct VideoDecodeWork {
        renderer::rhi::VideoDecodeDescription mDescription{};
        core::Ref<DecodedVideoFrame> mFrame{};
    };

    /** Decodes one playback's pictures with the GPU's video decoder and picks the frame to show. It
     * needs only the RHI: no frame graph, scene or render system.
     * Each frame: Prepare() on the CPU; then the decode work on a video-decode queue
     * ( RecordDecode, or DecodeVideo for each GetDecodeWork() entry ); then, once that has
     * finished, GetPicture() turns the frame into RGB ( ScreenPicture ). The caller places
     * barriers and the semaphore between the queues: GetDecodeWork() lists every surface a decode
     * reads or writes.
     */
    class VideoPlayer final : public core::ReferenceCounted<VideoPlayer> {
    public:
        /**
         * @param device Device that owns the decoder, its surfaces and the RGB texture.
         * @param bitstreams Optional cache that shares one bitstream per clip between players.
         */
        VideoPlayer( renderer::rhi::IGpuDevice &device, VideoPlaybackHandle playback, VideoBitstreamCache *bitstreams = nullptr );

        /** Creates the decoder from the first picture, schedules decodes and picks the frame to show. */
        auto Prepare() -> void;

        /** Records the pending decodes into a video-decode command list and marks them recorded. */
        auto RecordDecode( renderer::rhi::ICommandList &commands ) -> void;
        /** Drops decodes recorded by any consumer; pending ones remain. */
        auto ClearRecordedDecodeWork() -> void;

        /** The frame to show as RGB, and how it is composed. */
        MKT_NODISCARD auto GetPicture() const -> const ScreenPictureHandle &;

        MKT_NODISCARD auto GetDecodeWork() const -> eastl::span<const VideoDecodeWork>;
        MKT_NODISCARD auto GetPlayback() const -> const VideoPlaybackHandle &;
        MKT_NODISCARD auto GetCurrentFrame() const -> core::Ref<DecodedVideoFrame>;
        /** Changes whenever the frame to show or the decoder changes. */
        MKT_NODISCARD auto GetRevision() const -> core::u64;
        /** Pictures dropped without decoding because they were already late and nothing references them. */
        MKT_NODISCARD auto GetSkippedPictureCount() const -> core::u64;

    private:
        // [Internal types]
        struct ReferenceSlot {
            renderer::rhi::VideoReferencePicture mPicture{};
            bool mUsed{};
        };

    private:
        // [Internal usage]
        auto ResetDecoder() -> void;
        auto AcquireBitstream() -> void;
        auto PreparePicture( core::Ref<H264Picture> picture, core::Ref<DecodedVideoFrame> frame ) -> void;

        MKT_NODISCARD auto IsLate( const H264Picture &picture ) const -> bool;

    private:
        renderer::rhi::IGpuDevice *mDevice{};
        VideoBitstreamCache *mBitstreams{};

        // What plays, and its decoder.
        VideoPlaybackHandle mPlayback{};
        renderer::rhi::VideoDecoderHandle mDecoder{};
        core::Ref<VideoBitstream> mBitstream{};

        ScreenPictureHandle mPicture{};

        // Decoded frames: reusable, waiting to show, and the one on screen.
        eastl::vector<core::Ref<DecodedVideoFrame>> mFramePool{};
        eastl::deque<core::Ref<DecodedVideoFrame>> mDisplayQueue{};

        // References and work of the next decode.
        eastl::vector<ReferenceSlot> mDpb{};
        eastl::vector<VideoDecodeWork> mDecodeWork{};
        core::Ref<DecodedVideoFrame> mCurrentFrame{};

        // Revisions, to notice changes.
        core::u64 mEpoch{ ~core::u64{} };
        core::u64 mGeneration{};
        core::u64 mRevision{};

        core::u64 mSkippedPictures{};

        // Picture order count, as H.264 8.2.1 derives it.
        core::i32 mPreviousPocMsb{};
        core::i32 mPreviousPocLsb{};
        core::i32 mPreviousFrameNumber{};
        core::i32 mFrameNumberOffset{};

        bool mResetDecoder{ true };
    };

    using VideoPlayerHandle = core::Ref<VideoPlayer>;
}// namespace mikoto::mediaplayer

#endif
