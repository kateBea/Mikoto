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
#include <MediaPlayer/Video/VideoBitstream.hh>
#include <MediaPlayer/Video/VideoPlayback.hh>

namespace mikoto::mediaplayer {

    struct DecodedVideoFrame final : public core::ReferenceCounted<DecodedVideoFrame> {
        renderer::rhi::VideoSurfaceHandle mSurface{};
        Timestamp mPresentationTime{};
        core::u64 mGeneration{};
        core::u32 mSlot{};
        bool mRecorded{};
    };

    struct VideoDecodeWork {
        renderer::rhi::VideoDecodeDescription mDescription{};
        core::Ref<DecodedVideoFrame> mFrame{};
    };

    /** Push constants of VideoPresent_Comp.slang, which composes a decoded NV12 frame into RGB. */
    struct alignas( 16 ) VideoConversionParameters {
        // Which part of the picture shows, and where.
        core::float4 mUvRect{};      // xy scale, zw offset from video UV to decoded-surface UV ( coded crop )
        core::float4 mSourceRect{};  // the picture's crop in video UV: xy corner, zw size
        core::float4 mBorder{};      // rgb border colour ( linear ), w saturation

        // Look.
        core::float4 mTint{};        // rgb tint times 2^exposure, w contrast
        core::float4 mCrt{};         // x curvature, y scanline strength, z vignette, w scanline count

        core::float2 mChromaOffset{};// chroma siting, in decoded-surface UV
        core::float2 mFitScale{};    // output UV to picture UV around the centre: above 1 shows borders

        // Output size, and bindless descriptors.
        core::u32 mSize{};           // output width ( low 16 bits ), height ( high 16 bits )
        core::u32 mLuma{};           // bindless SRV of the R8 luma plane
        core::u32 mChroma{};         // bindless SRV of the R8G8 chroma plane
        core::u32 mOutput{};         // bindless UAV of the RGB output ( its mip 0 )
        core::u32 mSampler{};        // bindless linear clamp sampler
        core::u32 mFlags{};          // transfer, matrix, range, orientation, CRT ( VideoPresent_Comp )
        core::u32 mPadding[2]{};
    };

    /** Push constants of VideoMip_Comp.slang, which builds one level of the frame's mip chain. */
    struct alignas( 16 ) VideoMipParameters {
        core::float2 mInverseSize{};
        core::u32 mSource{};// bindless SRV of the level above
        core::u32 mTarget{};// bindless UAV of this level's scratch texture
        core::u32 mSampler{};
        core::u32 mPadding[3]{};
    };

    /** Decodes one playback's pictures with the GPU's video decoder and converts the frame to show
     * into an RGB texture. It needs only the RHI: no frame graph, scene or render system.
     * @details Each frame: Prepare() on the CPU; then the decode work on a video-decode queue
     * ( RecordDecode, or DecodeVideo for each GetDecodeWork() entry ); then, once that has
     * finished, one dispatch of VideoPresent_Comp with MakeConversionParameters on a compute
     * queue, and MarkConverted(). The caller places barriers and the semaphore between the
     * queues: GetDecodeWork() lists every surface a decode reads or writes, and the conversion
     * reads GetConversionSource() and writes GetTexture().
     *
     * With mip maps, each level 1..n-1 is then built into its own scratch texture
     * ( VideoMip_Comp with MakeMipParameters, reading the level above: GetTexture() for level 1 )
     * and copied into GetTexture()'s mip of the same level.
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
        /** The mapping, colour and look the next conversions use; the frame converts again on change. */
        auto SetPicture( const VideoPictureSettings &settings ) -> void;

        /** Records the pending decodes into a video-decode command list and marks them recorded. */
        auto RecordDecode( renderer::rhi::ICommandList &commands ) -> void;
        /** Drops decodes recorded by any consumer; pending ones remain. */
        auto ClearRecordedDecodeWork() -> void;

        auto MarkConverted() -> void;

        /** Whether the frame to show is decoded but not yet converted to RGB. */
        MKT_NODISCARD auto NeedsConversion() const -> bool;
        MKT_NODISCARD auto GetConversionSource() const -> renderer::rhi::VideoSurfaceHandle;
        MKT_NODISCARD auto MakeConversionParameters( core::u32 luma, core::u32 chroma, core::u32 output, core::u32 sampler ) const -> VideoConversionParameters;
        /** Thread groups of VideoPresent_Comp for the RGB texture. */
        MKT_NODISCARD auto GetConversionGroups() const -> core::uint3;

        /** Mip levels of GetTexture(); 1 without mip maps. */
        MKT_NODISCARD auto GetMipCount() const -> core::u32;
        /** The scratch texture level @p level ( 1..GetMipCount()-1 ) is built into before its copy. */
        MKT_NODISCARD auto GetMipScratch( core::u32 level ) const -> renderer::rhi::TextureHandle;
        MKT_NODISCARD auto MakeMipParameters( core::u32 level, core::u32 source, core::u32 target, core::u32 sampler ) const -> VideoMipParameters;
        MKT_NODISCARD auto GetMipGroups( core::u32 level ) const -> core::uint3;
        MKT_NODISCARD auto GetMipSize( core::u32 level ) const -> core::uint2;

        MKT_NODISCARD auto GetDecodeWork() const -> eastl::span<const VideoDecodeWork>;
        MKT_NODISCARD auto GetPlayback() const -> const VideoPlaybackHandle &;
        MKT_NODISCARD auto GetCurrentFrame() const -> core::Ref<DecodedVideoFrame>;
        /** The RGB frame, gamma-2.2 encoded like any colour map ( RGBA8, or RGBA16F for HDR clips ),
         * with its mip chain. Empty until the decoder exists. */
        MKT_NODISCARD auto GetTexture() const -> renderer::rhi::TextureHandle;
        /** Changes whenever the frame to show or the decoder changes. */
        MKT_NODISCARD auto GetRevision() const -> core::u64;
        /** Whether the frame to show has been converted, so the RGB texture holds it. */
        MKT_NODISCARD auto HasConverted() const -> bool;
        /** Whether the RGB texture holds any picture yet ( it may be the previous frame ). */
        MKT_NODISCARD auto HasPicture() const -> bool;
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
        auto EnsureOutput() -> void;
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

        // Output image and its mip chain.
        renderer::rhi::TextureHandle mOutput{};
        eastl::vector<renderer::rhi::TextureHandle> mMipScratch{};

        VideoPictureSettings mPicture{};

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
        core::u64 mConvertedGeneration{};
        core::u64 mRevision{};

        core::u64 mSkippedPictures{};

        // Picture order count, as H.264 8.2.1 derives it.
        core::i32 mPreviousPocMsb{};
        core::i32 mPreviousPocLsb{};
        core::i32 mPreviousFrameNumber{};
        core::i32 mFrameNumberOffset{};

        bool mResetDecoder{ true };
        bool mHasPicture{};
    };

    using VideoPlayerHandle = core::Ref<VideoPlayer>;
}// namespace mikoto::mediaplayer

#endif
