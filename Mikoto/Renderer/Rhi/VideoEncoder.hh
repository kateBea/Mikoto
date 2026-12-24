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

#ifndef MIKOTO_RENDERER_RHI_VIDEO_ENCODER_HH
#define MIKOTO_RENDERER_RHI_VIDEO_ENCODER_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/VideoDecoder.hh>
#include <Renderer/Rhi/VideoTypes.hh>

namespace mikoto::renderer::rhi {

    /** Whether a video keeps its quality or its size. */
    enum class VideoRateControl {
        /** The same quality in every picture, whatever its size. */
        eConstantQuality,
        /** An average bit rate, whatever the quality. */
        eBitrate,
    };

    /** The stream to make. */
    struct VideoEncoderDescription {
        VideoCodec mCodec{ VideoCodec::eH264 };

        // Even numbers: chroma has half the resolution.
        core::u32 mWidth{};
        core::u32 mHeight{};
        core::u32 mFrameRate{ 60 };

        VideoRateControl mRateControl{ VideoRateControl::eConstantQuality };
        /** Constant quality: H.264's quantizer, 0 ( lossless ) to 51 ( worst ). */
        core::u32 mQuantizer{ 22 };
        /** Bits a second. */
        core::u64 mBitrate{};

        /** A picture that needs no other one at least this often; seeking lands on them. */
        core::u32 mKeyFrameInterval{ 120 };

        /** Coded pictures the GPU may still be working on, each in a slot of its own. */
        core::u32 mSlotCount{ 4 };
    };

    /**
     * Encodes NV12 pictures, each predicted from the one before. For every picture, in this order:
     * ICommandList::WriteVideoPicture fills a surface, ICommandList::EncodeVideo encodes it into a
     * slot on the encode queue, ICommandList::ReadVideoPicture hands the slot to the CPU, and once
     * the GPU is done ReadPicture returns the bytes.
     */
    class IVideoEncoder : public DeviceObject {
    public:
        MKT_NODISCARD virtual auto CreateSurface() -> VideoSurfaceHandle = 0;

        /** The stream's parameter sets ( SPS and PPS ), with start codes. They go before the first picture. */
        MKT_NODISCARD virtual auto GetParameterSets() const -> eastl::span<const core::ubyte> = 0;

        /** Reads a slot's picture: its NAL units with start codes. The GPU has to be done with it.
         * @throws core::RuntimeException When the GPU could not encode it. */
        MKT_NODISCARD virtual auto ReadPicture( core::u32 slot ) -> eastl::vector<core::ubyte> = 0;

        ~IVideoEncoder() override = default;
    };

    using VideoEncoderHandle = core::Ref<IVideoEncoder>;

    /** A picture to encode, and the slot its result goes to. */
    struct VideoEncodeDescription {
        VideoEncoderHandle mEncoder{};
        VideoSurfaceHandle mPicture{};
        core::u32 mSlot{};
    };

    // =================================================
    // H.264, for the encoders
    // =================================================

    /**
     * Bits of the frame number and the picture order count in slice headers: enough for the longest
     * interval between key frames.
     */
    inline constexpr core::u32 kH264FrameNumberBits{ 12 };
    inline constexpr core::u32 kH264PictureOrderBits{ 13 };
    inline constexpr core::u32 kH264MaxKeyFrameInterval{ 1u << ( kH264FrameNumberBits - 1 ) };

    inline constexpr core::u32 kH264MacroblockSize{ 16 };

    /** H.273 code points of what the encoders are given: Rec. 709 colour with sRGB's transfer. */
    inline constexpr core::u8 kH264ColorPrimaries{ 1 };
    inline constexpr core::u8 kH264Transfer{ 13 };
    inline constexpr core::u8 kH264Matrix{ 1 };

    /** The reconstructed pictures kept: the one being written, and the one it is predicted from. */
    inline constexpr core::u32 kH264ReconstructionCount{ 2 };

    /** What the parameter sets of an encoded stream say. */
    struct H264StreamFormat {
        core::u32 mWidth{};
        core::u32 mHeight{};

        // Whole macroblocks.
        core::u32 mCodedWidth{};
        core::u32 mCodedHeight{};

        core::u32 mFrameRate{};
        /** Ten times the level: 41 is level 4.1. */
        core::u32 mLevel{};

        bool mCabac{};
        bool mTransform8x8{};
    };

    /** Where a picture stands in the stream. */
    struct H264PictureOrder {
        core::u32 mFrameNumber{};
        core::u32 mPictureOrderCount{};
        core::u32 mKeyFrameID{};

        /** Reconstructed pictures: where this one goes, and the one it is predicted from. */
        core::u32 mReconstruction{};
        core::u32 mReference{};

        bool mIsKeyFrame{};
    };

    /** Numbers the pictures of a stream as they are encoded. */
    class H264Sequence {
    public:
        explicit H264Sequence( core::u32 keyFrameInterval );

        MKT_NODISCARD auto Next() -> H264PictureOrder;

        /** The picture before the one Next returned last; what a key frame's is means nothing. */
        MKT_NODISCARD auto GetPrevious() const -> const H264PictureOrder &;

    private:
        H264PictureOrder mCurrent{};
        H264PictureOrder mPrevious{};

        core::u32 mKeyFrameInterval{};
        bool mStarted{};
    };

    MKT_NODISCARD auto MakeH264StreamFormat( const VideoEncoderDescription &description ) -> H264StreamFormat;

    /** Writes the SPS and the PPS, for APIs that leave them to the application. */
    MKT_NODISCARD auto WriteH264ParameterSets( const H264StreamFormat &format ) -> eastl::vector<core::ubyte>;
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_VIDEO_ENCODER_HH
