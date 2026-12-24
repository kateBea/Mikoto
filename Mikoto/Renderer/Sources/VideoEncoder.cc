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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Core/Exception.hh>

#include <Renderer/Rhi/VideoEncoder.hh>

// The syntax of the parameter sets, and the limits of the levels ( annex A, table A-1 ):
// https://www.itu.int/rec/T-REC-H.264

namespace mikoto::renderer::rhi {

    using namespace mikoto::core;

    // nal_ref_idc 3 and the type of the parameter sets.
    static constexpr ubyte kSpsHeader{ 0x67 };
    static constexpr ubyte kPpsHeader{ 0x68 };

    static constexpr u32 kHighProfile{ 100 };
    static constexpr u32 kUnspecifiedVideoFormat{ 5 };
    // Motion vectors as long as the syntax allows.
    static constexpr u32 kLog2MaxMotionVector{ 16 };

    // High profile codes a quarter more bits a second than a level's limit, which is given for Main.
    static constexpr u64 kHighProfileRate{ 1250 };

    struct H264Level {
        u32 mLevel{};
        u64 mMacroblocksPerSecond{};
        u64 mMacroblocksPerPicture{};
        u64 mKilobits{};
    };

    static constexpr eastl::array<H264Level, 12> kLevels{ {
        { 30, 40500, 1620, 10000 },
        { 31, 108000, 3600, 14000 },
        { 32, 216000, 5120, 20000 },
        { 40, 245760, 8192, 20000 },
        { 41, 245760, 8192, 50000 },
        { 42, 522240, 8704, 50000 },
        { 50, 589824, 22080, 135000 },
        { 51, 983040, 36864, 240000 },
        { 52, 2073600, 36864, 240000 },
        { 60, 4177920, 139264, 240000 },
        { 61, 8355840, 139264, 480000 },
        { 62, 16711680, 139264, 800000 },
    } };

    /** Writes one NAL unit bit by bit. */
    class NalWriter {
    public:
        auto Bits( u32 value, u32 count ) -> void {
            for ( u32 bit{ count }; bit > 0; --bit ) {
                mByte = static_cast<ubyte>( ( mByte << 1 ) | ( ( value >> ( bit - 1 ) ) & 1u ) );

                if ( ++mBitCount == kBitsPerByte ) {
                    mBytes.push_back( mByte );
                    mByte = 0;
                    mBitCount = 0;
                }
            }
        }

        auto Flag( bool value ) -> void {
            Bits( value ? 1u : 0u, 1 );
        }

        // Exp-Golomb: as many zeros as value + 1 has bits after its first, then value + 1.
        auto Unsigned( u32 value ) -> void {
            u32 length{};

            while ( ( ( value + 1 ) >> ( length + 1 ) ) != 0 ) {
                ++length;
            }

            Bits( 0, length );
            Bits( value + 1, length + 1 );
        }

        /** Ends the unit and adds it to @p stream: a start code, the header, and the bytes with a 3
         * wherever they would look like a start code. */
        auto Finish( ubyte header, eastl::vector<ubyte> &stream ) -> void {
            Flag( true );

            while ( mBitCount != 0 ) {
                Flag( false );
            }

            stream.insert( stream.end(), { 0, 0, 0, 1, header } );
            u32 zeros{};

            for ( const auto byte: mBytes ) {
                if ( zeros == 2 && byte <= 3 ) {
                    stream.push_back( 3 );
                    zeros = 0;
                }

                stream.push_back( byte );
                zeros = byte == 0 ? zeros + 1 : 0;
            }
        }

    private:
        static constexpr u32 kBitsPerByte{ 8 };

        eastl::vector<ubyte> mBytes{};
        ubyte mByte{};
        u32 mBitCount{};
    };

    // =================================================
    // H264Sequence
    // =================================================

    H264Sequence::H264Sequence( const u32 keyFrameInterval )
        : mKeyFrameInterval{ eastl::clamp( keyFrameInterval, 1u, kH264MaxKeyFrameInterval ) } {
    }

    auto H264Sequence::Next() -> H264PictureOrder {
        mPrevious = mCurrent;
        mCurrent.mIsKeyFrame = !mStarted || mPrevious.mFrameNumber + 1 == mKeyFrameInterval;
        mCurrent.mFrameNumber = mCurrent.mIsKeyFrame ? 0 : mPrevious.mFrameNumber + 1;

        // Two fields a frame, so counts are even.
        mCurrent.mPictureOrderCount = mCurrent.mFrameNumber * 2;

        // Consecutive key frames only have to differ.
        mCurrent.mKeyFrameID = mCurrent.mIsKeyFrame ? mPrevious.mKeyFrameID ^ 1u : mPrevious.mKeyFrameID;

        mCurrent.mReference = mPrevious.mReconstruction;
        mCurrent.mReconstruction = ( mPrevious.mReconstruction + 1 ) % kH264ReconstructionCount;
        mStarted = true;
        return mCurrent;
    }

    auto H264Sequence::GetPrevious() const -> const H264PictureOrder & {
        return mPrevious;
    }

    // =================================================
    // Stream format
    // =================================================

    auto MakeH264StreamFormat( const VideoEncoderDescription &description ) -> H264StreamFormat {
        if ( description.mWidth < 2 || description.mHeight < 2 || description.mWidth % 2 != 0 || description.mHeight % 2 != 0 || description.mFrameRate == 0 ) {
            MKT_THROW_INVALID_ARGUMENT( "An encoded video needs an even width and height, and a frame rate." );
        }

        const auto align{ []( u32 size ) { return ( size + kH264MacroblockSize - 1 ) / kH264MacroblockSize * kH264MacroblockSize; } };

        H264StreamFormat format{
            .mWidth = description.mWidth,
            .mHeight = description.mHeight,
            .mCodedWidth = align( description.mWidth ),
            .mCodedHeight = align( description.mHeight ),
            .mFrameRate = description.mFrameRate,
            .mCabac = true,
            .mTransform8x8 = true,
        };

        const u64 macroblocks{ u64{ format.mCodedWidth / kH264MacroblockSize } * ( format.mCodedHeight / kH264MacroblockSize ) };
        const u64 bitrate{ description.mRateControl == VideoRateControl::eBitrate ? description.mBitrate : 0 };

        const auto *level{ eastl::find_if( kLevels.begin(), kLevels.end(), [&]( const H264Level &candidate ) {
            return macroblocks <= candidate.mMacroblocksPerPicture && macroblocks * format.mFrameRate <= candidate.mMacroblocksPerSecond &&
                   bitrate <= candidate.mKilobits * kHighProfileRate;
        } ) };

        if ( level == kLevels.end() ) {
            MKT_THROW_RUNTIME_ERROR( "This size, frame rate and bit rate are more than H.264 allows." );
        }

        format.mLevel = level->mLevel;
        return format;
    }

    static auto WriteVui( NalWriter &writer, const H264StreamFormat &format ) -> void {
        writer.Flag( false );// aspect_ratio_info_present_flag
        writer.Flag( false );// overscan_info_present_flag

        writer.Flag( true );// video_signal_type_present_flag
        writer.Bits( kUnspecifiedVideoFormat, 3 );
        writer.Flag( false );// video_full_range_flag
        writer.Flag( true ); // colour_description_present_flag
        writer.Bits( kH264ColorPrimaries, 8 );
        writer.Bits( kH264Transfer, 8 );
        writer.Bits( kH264Matrix, 8 );

        writer.Flag( false );// chroma_loc_info_present_flag

        writer.Flag( true );// timing_info_present_flag, in fields
        writer.Bits( 1, 32 );
        writer.Bits( format.mFrameRate * 2, 32 );
        writer.Flag( false );// fixed_frame_rate_flag

        writer.Flag( false );// nal_hrd_parameters_present_flag
        writer.Flag( false );// vcl_hrd_parameters_present_flag
        writer.Flag( false );// pic_struct_present_flag

        // Pictures show in the order they are coded, so players don't have to wait for later ones.
        writer.Flag( true );// bitstream_restriction_flag
        writer.Flag( true );// motion_vectors_over_pic_boundaries_flag
        writer.Unsigned( 0 );
        writer.Unsigned( 0 );
        writer.Unsigned( kLog2MaxMotionVector );
        writer.Unsigned( kLog2MaxMotionVector );
        writer.Unsigned( 0 );// max_num_reorder_frames
        writer.Unsigned( 1 );// max_dec_frame_buffering
    }

    static auto WriteSps( const H264StreamFormat &format, eastl::vector<ubyte> &stream ) -> void {
        NalWriter writer{};
        writer.Bits( kHighProfile, 8 );
        writer.Bits( 0, 8 );// constraint flags
        writer.Bits( format.mLevel, 8 );
        writer.Unsigned( 0 );// seq_parameter_set_id

        writer.Unsigned( 1 );// chroma_format_idc: 4:2:0
        writer.Unsigned( 0 );// bit_depth_luma_minus8
        writer.Unsigned( 0 );// bit_depth_chroma_minus8
        writer.Flag( false );// qpprime_y_zero_transform_bypass_flag
        writer.Flag( false );// seq_scaling_matrix_present_flag

        writer.Unsigned( kH264FrameNumberBits - 4 );
        writer.Unsigned( 0 );// pic_order_cnt_type
        writer.Unsigned( kH264PictureOrderBits - 4 );
        writer.Unsigned( kH264ReconstructionCount - 1 );// max_num_ref_frames
        writer.Flag( false );                           // gaps_in_frame_num_value_allowed_flag

        writer.Unsigned( format.mCodedWidth / kH264MacroblockSize - 1 );
        writer.Unsigned( format.mCodedHeight / kH264MacroblockSize - 1 );
        writer.Flag( true );// frame_mbs_only_flag
        writer.Flag( true );// direct_8x8_inference_flag

        // The cropping is in chroma samples, right and bottom only.
        const auto cropRight{ ( format.mCodedWidth - format.mWidth ) / 2 };
        const auto cropBottom{ ( format.mCodedHeight - format.mHeight ) / 2 };
        writer.Flag( cropRight != 0 || cropBottom != 0 );

        if ( cropRight != 0 || cropBottom != 0 ) {
            writer.Unsigned( 0 );
            writer.Unsigned( cropRight );
            writer.Unsigned( 0 );
            writer.Unsigned( cropBottom );
        }

        writer.Flag( true );// vui_parameters_present_flag
        WriteVui( writer, format );
        writer.Finish( kSpsHeader, stream );
    }

    static auto WritePps( const H264StreamFormat &format, eastl::vector<ubyte> &stream ) -> void {
        NalWriter writer{};
        writer.Unsigned( 0 );// pic_parameter_set_id
        writer.Unsigned( 0 );// seq_parameter_set_id
        writer.Flag( format.mCabac );
        writer.Flag( false );// bottom_field_pic_order_in_frame_present_flag
        writer.Unsigned( 0 );// num_slice_groups_minus1
        writer.Unsigned( 0 );// num_ref_idx_l0_default_active_minus1
        writer.Unsigned( 0 );// num_ref_idx_l1_default_active_minus1
        writer.Flag( false );// weighted_pred_flag
        writer.Bits( 0, 2 ); // weighted_bipred_idc

        // Signed codes, all zero: pic_init_qp_minus26, pic_init_qs_minus26, chroma_qp_index_offset.
        writer.Unsigned( 0 );
        writer.Unsigned( 0 );
        writer.Unsigned( 0 );

        writer.Flag( true ); // deblocking_filter_control_present_flag
        writer.Flag( false );// constrained_intra_pred_flag
        writer.Flag( false );// redundant_pic_cnt_present_flag

        writer.Flag( format.mTransform8x8 );
        writer.Flag( false );// pic_scaling_matrix_present_flag
        writer.Unsigned( 0 );// second_chroma_qp_index_offset
        writer.Finish( kPpsHeader, stream );
    }

    auto WriteH264ParameterSets( const H264StreamFormat &format ) -> eastl::vector<ubyte> {
        eastl::vector<ubyte> stream{};
        WriteSps( format, stream );
        WritePps( format, stream );
        return stream;
    }
}// namespace mikoto::renderer::rhi
