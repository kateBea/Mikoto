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

#include <cstring>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Platform.hh>
#include <Core/Types.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

#include <Renderer/Rhi/D3D12/D3D12Buffer.hh>
#include <Renderer/Rhi/D3D12/D3D12Device.hh>
#include <Renderer/Rhi/D3D12/D3D12VideoEncoder.hh>

// https://learn.microsoft.com/en-us/windows/win32/medfound/direct3d-12-video-overview
// https://microsoft.github.io/DirectX-Specs/d3d/D3D12VideoEncoding.html

namespace mikoto::renderer::d3d12 {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    // Peaks of a variable bit rate, over its average.
    static constexpr u64 kPeakBitrateRatio{ 2 };

    // The slice of a texture's reconstructions, and NV12's two planes.
    static constexpr UINT kPlaneCount{ 2 };

    // Ten times the level, at the place of its name in D3D12_VIDEO_ENCODER_LEVELS_H264 ( 1b counts as 10 ).
    static constexpr eastl::array<u32, 20> kLevels{ 10, 10, 11, 12, 13, 20, 21, 22, 30, 31, 32, 40, 41, 42, 50, 51, 52, 60, 61, 62 };

    static auto GetResource( const BufferHandle& buffer ) -> ID3D12Resource* {
        return *core::checked_cast<const Buffer*>( buffer.GetPtr() );
    }

    static auto MakeSliceBarrier( ID3D12Resource* texture, UINT slice, D3D12_BARRIER_LAYOUT before, D3D12_BARRIER_LAYOUT after,
        D3D12_BARRIER_ACCESS accessBefore, D3D12_BARRIER_ACCESS accessAfter ) -> D3D12_TEXTURE_BARRIER {
        const bool discard{ before == D3D12_BARRIER_LAYOUT_UNDEFINED };

        return D3D12_TEXTURE_BARRIER{
            .SyncBefore = discard ? D3D12_BARRIER_SYNC_NONE : D3D12_BARRIER_SYNC_VIDEO_ENCODE,
            .SyncAfter = D3D12_BARRIER_SYNC_VIDEO_ENCODE,
            .AccessBefore = discard ? D3D12_BARRIER_ACCESS_NO_ACCESS : accessBefore,
            .AccessAfter = accessAfter,
            .LayoutBefore = before,
            .LayoutAfter = after,
            .pResource = texture,
            .Subresources = {
                .IndexOrFirstMipLevel = 0,
                .NumMipLevels = 1,
                .FirstArraySlice = slice,
                .NumArraySlices = 1,
                .FirstPlane = 0,
                .NumPlanes = kPlaneCount,
            },
            .Flags = discard ? D3D12_TEXTURE_BARRIER_FLAG_DISCARD : D3D12_TEXTURE_BARRIER_FLAG_NONE,
        };
    }

    VideoEncoder::VideoEncoder( const VideoEncoderDescription& description )
        : mDescription{ description }, mFormat{ MakeH264StreamFormat( description ) }, mSequence{ description.mKeyFrameInterval } {
    }

    auto VideoEncoder::DescribeProfile() -> D3D12_VIDEO_ENCODER_PROFILE_DESC {
        D3D12_VIDEO_ENCODER_PROFILE_DESC profile{};
        profile.DataSize = sizeof( mProfile );
        profile.pH264Profile = &mProfile;
        return profile;
    }

    auto VideoEncoder::DescribeLevel() -> D3D12_VIDEO_ENCODER_LEVEL_SETTING {
        D3D12_VIDEO_ENCODER_LEVEL_SETTING level{};
        level.DataSize = sizeof( mLevel );
        level.pH264LevelSetting = &mLevel;
        return level;
    }

    auto VideoEncoder::DescribeCodec() -> D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION {
        D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION codec{};
        codec.DataSize = sizeof( mCodec );
        codec.pH264Config = &mCodec;
        return codec;
    }

    auto VideoEncoder::DescribeGroupOfPictures() -> D3D12_VIDEO_ENCODER_SEQUENCE_GOP_STRUCTURE {
        D3D12_VIDEO_ENCODER_SEQUENCE_GOP_STRUCTURE group{};
        group.DataSize = sizeof( mGroupOfPictures );
        group.pH264GroupOfPictures = &mGroupOfPictures;
        return group;
    }

    auto VideoEncoder::DescribeRateControl() const -> D3D12_VIDEO_ENCODER_RATE_CONTROL {
        D3D12_VIDEO_ENCODER_RATE_CONTROL control{};
        control.TargetFrameRate = { mDescription.mFrameRate, 1 };

        if ( mDescription.mRateControl == VideoRateControl::eConstantQuality ) {
            control.Mode = D3D12_VIDEO_ENCODER_RATE_CONTROL_MODE_CQP;
            control.ConfigParams.DataSize = sizeof( mConstantQuality );
            control.ConfigParams.pConfiguration_CQP = &mConstantQuality;
        }
        else {
            control.Mode = D3D12_VIDEO_ENCODER_RATE_CONTROL_MODE_VBR;
            control.ConfigParams.DataSize = sizeof( mVariableBitrate );
            control.ConfigParams.pConfiguration_VBR = &mVariableBitrate;
        }

        return control;
    }

    auto VideoEncoder::Initialize() -> void {
        auto* device{ core::checked_cast<Device*>( mDevice ) };
        Microsoft::WRL::ComPtr<ID3D12VideoDevice3> video{};

        if ( FAILED( device->GetVideoDevice()->QueryInterface( IID_PPV_ARGS( &video ) ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "This version of Windows has no video encoding for D3D12." );
        }

        ChooseSettings( *video.Get() );
        mParameterSets = WriteH264ParameterSets( mFormat );

        D3D12_VIDEO_ENCODER_DESC encoder{};
        encoder.EncodeCodec = D3D12_VIDEO_ENCODER_CODEC_H264;
        encoder.EncodeProfile = DescribeProfile();
        encoder.InputFormat = DXGI_FORMAT_NV12;
        encoder.CodecConfiguration = DescribeCodec();
        encoder.MaxMotionEstimationPrecision = D3D12_VIDEO_ENCODER_MOTION_ESTIMATION_PRECISION_MODE_MAXIMUM;
        ThrowIfFailed( video->CreateVideoEncoder( &encoder, IID_PPV_ARGS( &mEncoder ) ) );

        D3D12_VIDEO_ENCODER_HEAP_DESC heap{};
        heap.EncodeCodec = D3D12_VIDEO_ENCODER_CODEC_H264;
        heap.EncodeProfile = DescribeProfile();
        heap.EncodeLevel = DescribeLevel();
        heap.ResolutionsListCount = 1;
        heap.pResolutionList = &mResolution;
        ThrowIfFailed( video->CreateVideoEncoderHeap( &heap, IID_PPV_ARGS( &mHeap ) ) );

        mReconstructions = Ref<VideoImageStorage>::New( mFormat.mCodedWidth, mFormat.mCodedHeight,
            D3D12_RESOURCE_FLAG_VIDEO_ENCODE_REFERENCE_ONLY | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE, kH264ReconstructionCount );
        static_cast<DeviceObject*>( mReconstructions.GetPtr() )->Initialize( mDevice );

        CreateOutputs( *video.Get() );
        mIsAllocated = true;
    }

    auto VideoEncoder::ChooseSettings( ID3D12VideoDevice3& device ) -> void {
        D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_H264 h264{};
        D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT codec{};
        codec.Codec = D3D12_VIDEO_ENCODER_CODEC_H264;
        codec.Profile = DescribeProfile();
        codec.CodecSupportLimits.DataSize = sizeof( h264 );
        codec.CodecSupportLimits.pH264Support = &h264;

        if ( FAILED( device.CheckFeatureSupport( D3D12_FEATURE_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT, &codec, sizeof( codec ) ) ) || !codec.IsSupported ) {
            MKT_THROW_RUNTIME_ERROR( "This GPU cannot encode H.264." );
        }

        mFormat.mCabac = ( h264.SupportFlags & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_H264_FLAG_CABAC_ENCODING_SUPPORT ) != 0;
        mFormat.mTransform8x8 = ( h264.SupportFlags & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_H264_FLAG_ADAPTIVE_8x8_TRANSFORM_ENCODING_SUPPORT ) != 0;

        mCodec.ConfigurationFlags = D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_NONE;
        mCodec.ConfigurationFlags |= mFormat.mCabac ? D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_ENABLE_CABAC_ENCODING : D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_NONE;
        mCodec.ConfigurationFlags |= mFormat.mTransform8x8 ? D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_USE_ADAPTIVE_8x8_TRANSFORM : D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_NONE;

        mGroupOfPictures.GOPLength = mDescription.mKeyFrameInterval;
        mGroupOfPictures.PPicturePeriod = 1;
        mGroupOfPictures.pic_order_cnt_type = 0;
        mGroupOfPictures.log2_max_frame_num_minus4 = kH264FrameNumberBits - 4;
        mGroupOfPictures.log2_max_pic_order_cnt_lsb_minus4 = kH264PictureOrderBits - 4;

        mConstantQuality.ConstantQP_FullIntracodedFrame = mDescription.mQuantizer;
        mConstantQuality.ConstantQP_InterPredictedFrame_PrevRefOnly = mDescription.mQuantizer;
        mConstantQuality.ConstantQP_InterPredictedFrame_BiDirectionalRef = mDescription.mQuantizer;
        mVariableBitrate.TargetAvgBitRate = mDescription.mBitrate;
        mVariableBitrate.PeakBitRate = mDescription.mBitrate * kPeakBitrateRatio;

        mResolution = { mFormat.mCodedWidth, mFormat.mCodedHeight };

        // The driver checks all of it together, and names the level it needs.
        D3D12_FEATURE_DATA_VIDEO_ENCODER_RESOLUTION_SUPPORT_LIMITS limits{};
        D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT support{};
        support.Codec = D3D12_VIDEO_ENCODER_CODEC_H264;
        support.InputFormat = DXGI_FORMAT_NV12;
        support.CodecConfiguration = DescribeCodec();
        support.CodecGopSequence = DescribeGroupOfPictures();
        support.RateControl = DescribeRateControl();
        support.IntraRefresh = D3D12_VIDEO_ENCODER_INTRA_REFRESH_MODE_NONE;
        support.SubregionFrameEncoding = D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_FULL_FRAME;
        support.ResolutionsListCount = 1;
        support.pResolutionList = &mResolution;
        support.MaxReferenceFramesInDPB = kH264ReconstructionCount - 1;
        support.SuggestedProfile = DescribeProfile();
        support.SuggestedLevel = DescribeLevel();
        support.pResolutionDependentSupport = &limits;

        if ( FAILED( device.CheckFeatureSupport( D3D12_FEATURE_VIDEO_ENCODER_SUPPORT, &support, sizeof( support ) ) ) ||
             ( support.SupportFlags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_GENERAL_SUPPORT_OK ) == 0 ) {
            MKT_THROW_RUNTIME_ERROR( "This GPU cannot encode H.264 of this size and frame rate." );
        }

        mProfile = D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH;
        mFormat.mLevel = kLevels[eastl::min<usize>( mLevel, kLevels.size() - 1 )];
    }

    auto VideoEncoder::CreateOutputs( ID3D12VideoDevice3& device ) -> void {
        D3D12_FEATURE_DATA_VIDEO_ENCODER_RESOURCE_REQUIREMENTS requirements{};
        requirements.Codec = D3D12_VIDEO_ENCODER_CODEC_H264;
        requirements.Profile = DescribeProfile();
        requirements.InputFormat = DXGI_FORMAT_NV12;
        requirements.PictureTargetResolution = mResolution;
        ThrowIfFailed( device.CheckFeatureSupport( D3D12_FEATURE_VIDEO_ENCODER_RESOURCE_REQUIREMENTS, &requirements, sizeof( requirements ) ) );

        if ( !requirements.IsSupported ) {
            MKT_THROW_RUNTIME_ERROR( "This GPU cannot encode H.264 of this size." );
        }

        const auto alignment{ eastl::max( { requirements.CompressedBitstreamBufferAccessAlignment, requirements.EncoderMetadataBufferAccessAlignment, 1u } ) };

        const auto create{ [&]( const char* name, usize size, HeapType heap ) {
            const bool readback{ heap == HeapType::eReadback };

            return mDevice->CreateBuffer( BufferCreateDescription{}
                .SetName( name )
                .SetByteSize( ( size + alignment - 1 ) / alignment * alignment )
                .SetHeapType( heap )
                .SetCpuAccessType( readback ? AccessType::eRead : AccessType::eNone )
                .SetResourceType( ResourceType::eRawBuffer_SRV )
                .SetBufferUsage( readback ? BufferUsageFlagsBits::CopyDest : BufferUsageFlagsBits::VideoEncodeDestination | BufferUsageFlagsBits::CopySource ) );
        } };

        // A coded picture is smaller than the picture itself: NV12 has 12 bits a pixel.
        const auto pictureSize{ usize{ mFormat.mCodedWidth } * mFormat.mCodedHeight * 3 / 2 };
        const auto metadataSize{ sizeof( D3D12_VIDEO_ENCODER_OUTPUT_METADATA ) + sizeof( D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA ) };

        for ( u32 slot{}; slot < mDescription.mSlotCount; ++slot ) {
            mOutputs.push_back( Output{
                .mPicture = create( "Encoded picture", pictureSize, HeapType::eDeviceLocal ),
                .mNativeMetadata = create( "Encoder metadata", requirements.MaxEncoderOutputMetadataBufferSize, HeapType::eDeviceLocal ),
                .mMetadata = create( "Encoded picture size", metadataSize, HeapType::eDeviceLocal ),
                .mPictureReadback = create( "Encoded picture readback", pictureSize, HeapType::eReadback ),
                .mMetadataReadback = create( "Encoded picture size readback", metadataSize, HeapType::eReadback ),
            } );
        }
    }

    auto VideoEncoder::Record( ID3D12VideoEncodeCommandList3& commands, ID3D12Resource* picture, const u32 slot ) -> void {
        const auto order{ mSequence.Next() };
        const auto& previous{ mSequence.GetPrevious() };
        auto* reconstructions{ mReconstructions->GetResource() };
        auto& output{ mOutputs[slot] };

        // The previous picture was written to; now it is read, and this one goes to the other slice.
        eastl::array<D3D12_TEXTURE_BARRIER, 2> roles{
            MakeSliceBarrier( reconstructions, order.mReconstruction, D3D12_BARRIER_LAYOUT_UNDEFINED, D3D12_BARRIER_LAYOUT_VIDEO_ENCODE_WRITE,
                D3D12_BARRIER_ACCESS_NO_ACCESS, D3D12_BARRIER_ACCESS_VIDEO_ENCODE_WRITE ),
            MakeSliceBarrier( reconstructions, order.mReference, D3D12_BARRIER_LAYOUT_VIDEO_ENCODE_WRITE, D3D12_BARRIER_LAYOUT_VIDEO_ENCODE_READ,
                D3D12_BARRIER_ACCESS_VIDEO_ENCODE_WRITE, D3D12_BARRIER_ACCESS_VIDEO_ENCODE_READ ),
        };

        // Its old contents go, but whatever still reads them has to finish first.
        roles[0].SyncBefore = mStarted ? D3D12_BARRIER_SYNC_VIDEO_ENCODE : D3D12_BARRIER_SYNC_NONE;

        D3D12_BARRIER_GROUP group{};
        group.Type = D3D12_BARRIER_TYPE_TEXTURE;
        group.NumBarriers = mStarted ? 2 : 1;
        group.pTextureBarriers = roles.data();
        commands.Barrier( 1, &group );
        mStarted = true;

        // The one picture this one may be predicted from.
        ID3D12Resource* referenceTexture{ reconstructions };
        UINT referenceSlice{ order.mReference };
        UINT referenceIndex{};

        D3D12_VIDEO_ENCODER_REFERENCE_PICTURE_DESCRIPTOR_H264 reference{};
        reference.PictureOrderCountNumber = previous.mPictureOrderCount;
        reference.FrameDecodingOrderNumber = previous.mFrameNumber;

        D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264 h264{};
        h264.FrameType = order.mIsKeyFrame ? D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_IDR_FRAME : D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_P_FRAME;
        h264.idr_pic_id = order.mKeyFrameID;
        h264.PictureOrderCountNumber = order.mPictureOrderCount;
        h264.FrameDecodingOrderNumber = order.mFrameNumber;

        D3D12_VIDEO_ENCODER_ENCODEFRAME_INPUT_ARGUMENTS input{};
        input.SequenceControlDesc.IntraRefreshConfig.Mode = D3D12_VIDEO_ENCODER_INTRA_REFRESH_MODE_NONE;
        input.SequenceControlDesc.RateControl = DescribeRateControl();
        input.SequenceControlDesc.PictureTargetResolution = mResolution;
        input.SequenceControlDesc.SelectedLayoutMode = D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_FULL_FRAME;
        input.SequenceControlDesc.CodecGopSequence = DescribeGroupOfPictures();
        input.PictureControlDesc.Flags = D3D12_VIDEO_ENCODER_PICTURE_CONTROL_FLAG_USED_AS_REFERENCE_PICTURE;
        input.PictureControlDesc.PictureControlCodecData.DataSize = sizeof( h264 );
        input.PictureControlDesc.PictureControlCodecData.pH264PicData = &h264;
        input.pInputFrame = picture;

        if ( !order.mIsKeyFrame ) {
            h264.List0ReferenceFramesCount = 1;
            h264.pList0ReferenceFrames = &referenceIndex;
            h264.ReferenceFramesReconPictureDescriptorsCount = 1;
            h264.pReferenceFramesReconPictureDescriptors = &reference;

            input.PictureControlDesc.ReferenceFrames.NumTexture2Ds = 1;
            input.PictureControlDesc.ReferenceFrames.ppTexture2Ds = &referenceTexture;
            input.PictureControlDesc.ReferenceFrames.pSubresources = &referenceSlice;
        }

        D3D12_VIDEO_ENCODER_ENCODEFRAME_OUTPUT_ARGUMENTS result{};
        result.Bitstream.pBuffer = GetResource( output.mPicture );
        result.ReconstructedPicture.pReconstructedPicture = reconstructions;
        result.ReconstructedPicture.ReconstructedPictureSubresource = order.mReconstruction;
        result.EncoderOutputMetadata.pBuffer = GetResource( output.mNativeMetadata );
        commands.EncodeFrame( mEncoder.Get(), mHeap.Get(), &input, &result );

        // The driver's metadata, translated to the API's layout.
        D3D12_BUFFER_BARRIER written{};
        written.SyncBefore = D3D12_BARRIER_SYNC_VIDEO_ENCODE;
        written.SyncAfter = D3D12_BARRIER_SYNC_VIDEO_ENCODE;
        written.AccessBefore = D3D12_BARRIER_ACCESS_VIDEO_ENCODE_WRITE;
        written.AccessAfter = D3D12_BARRIER_ACCESS_VIDEO_ENCODE_READ;
        written.pResource = result.EncoderOutputMetadata.pBuffer;
        written.Size = UINT64_MAX;

        D3D12_BARRIER_GROUP metadata{};
        metadata.Type = D3D12_BARRIER_TYPE_BUFFER;
        metadata.NumBarriers = 1;
        metadata.pBufferBarriers = &written;
        commands.Barrier( 1, &metadata );

        D3D12_VIDEO_ENCODER_RESOLVE_METADATA_INPUT_ARGUMENTS resolve{};
        resolve.EncoderCodec = D3D12_VIDEO_ENCODER_CODEC_H264;
        resolve.EncoderProfile = DescribeProfile();
        resolve.EncoderInputFormat = DXGI_FORMAT_NV12;
        resolve.EncodedPictureEffectiveResolution = mResolution;
        resolve.HWLayoutMetadata = result.EncoderOutputMetadata;

        D3D12_VIDEO_ENCODER_RESOLVE_METADATA_OUTPUT_ARGUMENTS resolved{};
        resolved.ResolvedLayoutMetadata.pBuffer = GetResource( output.mMetadata );
        commands.ResolveEncoderOutputMetadata( &resolve, &resolved );
    }

    auto VideoEncoder::RecordReadback( ID3D12GraphicsCommandList7& commands, const u32 slot ) -> void {
        const auto& output{ mOutputs[slot] };
        commands.CopyResource( GetResource( output.mPictureReadback ), GetResource( output.mPicture ) );
        commands.CopyResource( GetResource( output.mMetadataReadback ), GetResource( output.mMetadata ) );
    }

    auto VideoEncoder::ReadPicture( const u32 slot ) -> eastl::vector<ubyte> {
        const auto& output{ mOutputs[slot] };
        auto picture{ output.mPictureReadback };
        auto size{ output.mMetadataReadback };

        D3D12_VIDEO_ENCODER_OUTPUT_METADATA metadata{};

        if ( const auto* mapped{ mDevice->Map( size.GetPtr() ) } ) {
            std::memcpy( &metadata, mapped, sizeof( metadata ) );
            mDevice->UnMap( size.GetPtr() );
        }

        if ( metadata.EncodeErrorFlags != 0 || metadata.EncodedBitstreamWrittenBytesCount == 0 || metadata.EncodedBitstreamWrittenBytesCount > picture->GetSizeBytes() ) {
            MKT_THROW_RUNTIME_ERROR( "The GPU could not encode a video picture." );
        }

        const auto* mapped{ static_cast<const ubyte*>( mDevice->Map( picture.GetPtr() ) ) };

        if ( !mapped ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot map an encoded video picture." );
        }

        eastl::vector<ubyte> bytes( mapped, mapped + metadata.EncodedBitstreamWrittenBytesCount );
        mDevice->UnMap( picture.GetPtr() );
        return bytes;
    }

    auto VideoEncoder::CreateSurface() -> VideoSurfaceHandle {
        VideoSurfaceHandle surface{ Ref<VideoSurface>::New( mFormat.mCodedWidth, mFormat.mCodedHeight, false, false ) };
        surface->Initialize( mDevice );
        return surface;
    }

    auto VideoEncoder::GetParameterSets() const -> eastl::span<const ubyte> {
        return mParameterSets;
    }

    auto VideoEncoder::GetSlotCount() const -> u32 {
        return mDescription.mSlotCount;
    }

    auto VideoEncoder::Destroy() -> void {
        mOutputs.clear();
        mReconstructions.Reset();
        mHeap.Reset();
        mEncoder.Reset();
        mIsAllocated = false;
    }

    VideoEncoder::~VideoEncoder() {
        Destroy();
    }
}// namespace mikoto::renderer::d3d12

#endif
