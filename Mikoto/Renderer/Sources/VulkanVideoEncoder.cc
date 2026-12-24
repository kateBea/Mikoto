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

#include <Core/Exception.hh>

#include <Renderer/Rhi/Vulkan/VulkanBuffer.hh>
#include <Renderer/Rhi/Vulkan/VulkanDevice.hh>
#include <Renderer/Rhi/Vulkan/VulkanHelpers.hh>
#include <Renderer/Rhi/Vulkan/VulkanVideoEncoder.hh>

// https://docs.vulkan.org/spec/latest/chapters/videocoding.html
// https://docs.vulkan.org/features/latest/features/proposals/VK_KHR_video_encode_h264.html

namespace mikoto::renderer::vulkan {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    // What the quantizer in the parameter sets starts from.
    static constexpr i32 kDefaultQuantizer{ 26 };

    // The rate control's buffer: how far ahead or behind the bit rate it may get.
    static constexpr u32 kVirtualBufferMilliseconds{ 1000 };
    static constexpr u32 kInitialBufferMilliseconds{ 500 };
    // Peaks of a variable bit rate, over its average.
    static constexpr u64 kPeakBitrateRatio{ 2 };

    static constexpr VkImageUsageFlags kSurfaceUsage{ VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
    static constexpr VkImageUsageFlags kReconstructionUsage{ VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR };

    // =================================================
    // VideoEncodeSurface
    // =================================================

    VideoEncodeSurface::VideoEncodeSurface( const VkVideoProfileInfoKHR &profile, const VkExtent2D extent )
        : mStorage{ Ref<VideoImageStorage>::New( profile, extent, kSurfaceUsage ) },
          mExtent{ extent } {
    }

    auto VideoEncodeSurface::Initialize() -> void {
        static_cast<DeviceObject *>( mStorage.GetPtr() )->Initialize( mDevice );

        auto usage{ initializers::ImageViewUsageCreateInfo() };
        usage.usage = VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR;

        auto view{ initializers::ImageViewCreateInfo() };
        view.pNext = &usage;
        view.image = mStorage->GetImage();
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;
        view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

        mImage = core::checked_cast<Device *>( mDevice )->CreateTexture( ExternalTextureDescription{
            .mWidth = mExtent.width,
            .mHeight = mExtent.height,
            .mSurfaceFormat = Format::eNV12,
            .mImageViewCreateInfo = view,
            .mUsage = TextureUsageFlagsBits::None,
            .mOwner = mStorage,
        } );
        mIsAllocated = true;
    }

    auto VideoEncodeSurface::Destroy() -> void {
        mImage.Reset();
        mStorage.Reset();
    }

    VideoEncodeSurface::~VideoEncodeSurface() {
        Destroy();
    }

    auto VideoEncodeSurface::GetImage() const -> TextureHandle {
        return mImage;
    }

    auto VideoEncodeSurface::GetLumaImage() const -> TextureHandle {
        return {};
    }

    auto VideoEncodeSurface::GetChromaImage() const -> TextureHandle {
        return {};
    }

    auto VideoEncodeSurface::GetNativeImage() const -> VkImage {
        return mStorage->GetImage();
    }

    // =================================================
    // VideoEncoder
    // =================================================

    VideoEncoder::VideoEncoder( const VideoEncoderDescription &description )
        : mDescription{ description }, mFormat{ MakeH264StreamFormat( description ) }, mSequence{ description.mKeyFrameInterval } {
    }

    auto VideoEncoder::Initialize() -> void {
        QueryCapabilities();
        CreateSession();
        CreateParameters();
        CreateReconstructions();
        CreateOutputs();
        mIsAllocated = true;
    }

    auto VideoEncoder::QueryCapabilities() -> void {
        auto *device{ core::checked_cast<Device *>( mDevice ) };

        mH264Profile = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_PROFILE_INFO_KHR };
        mH264Profile.stdProfileIdc = STD_VIDEO_H264_PROFILE_IDC_HIGH;

        mProfile = initializers::VideoProfileInfoKHR();
        mProfile.pNext = &mH264Profile;
        mProfile.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_ENCODE_H264_BIT_KHR;
        mProfile.chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR;
        mProfile.lumaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
        mProfile.chromaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;

        mH264Capabilities = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_CAPABILITIES_KHR };
        mEncodeCapabilities = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_CAPABILITIES_KHR };
        mEncodeCapabilities.pNext = &mH264Capabilities;
        mCapabilities = initializers::VideoCapabilitiesKHR();
        mCapabilities.pNext = &mEncodeCapabilities;

        MKT_VK_CHECK( vkGetPhysicalDeviceVideoCapabilitiesKHR( device->GetPhysicalDevice()->mPhysicalDevice, &mProfile, &mCapabilities ) );

        // Some encoders work on larger blocks than a macroblock.
        const auto align{ []( u32 size, u32 granularity ) { return ( size + granularity - 1 ) / granularity * granularity; } };
        mFormat.mCodedWidth = align( mFormat.mCodedWidth, eastl::max( mCapabilities.pictureAccessGranularity.width, kH264MacroblockSize ) );
        mFormat.mCodedHeight = align( mFormat.mCodedHeight, eastl::max( mCapabilities.pictureAccessGranularity.height, kH264MacroblockSize ) );
        mExtent = { mFormat.mCodedWidth, mFormat.mCodedHeight };

        if ( mExtent.width < mCapabilities.minCodedExtent.width || mExtent.height < mCapabilities.minCodedExtent.height ||
             mExtent.width > mCapabilities.maxCodedExtent.width || mExtent.height > mCapabilities.maxCodedExtent.height ||
             mCapabilities.maxDpbSlots < kH264ReconstructionCount || mCapabilities.maxActiveReferencePictures == 0 ||
             mH264Capabilities.maxPPictureL0ReferenceCount == 0 || GetH264Level( static_cast<int>( mFormat.mLevel ) ) > mH264Capabilities.maxLevelIdc ) {
            MKT_THROW_RUNTIME_ERROR( "This GPU cannot encode H.264 of this size and frame rate." );
        }

        mFormat.mCabac = ( mH264Capabilities.stdSyntaxFlags & VK_VIDEO_ENCODE_H264_STD_ENTROPY_CODING_MODE_FLAG_SET_BIT_KHR ) != 0;
        mFormat.mTransform8x8 = ( mH264Capabilities.stdSyntaxFlags & VK_VIDEO_ENCODE_H264_STD_TRANSFORM_8X8_MODE_FLAG_SET_BIT_KHR ) != 0;

        const bool bitrate{ mDescription.mRateControl == VideoRateControl::eBitrate };
        const auto mode{ !bitrate ? VK_VIDEO_ENCODE_RATE_CONTROL_MODE_DISABLED_BIT_KHR
                                  : ( mEncodeCapabilities.rateControlModes & VK_VIDEO_ENCODE_RATE_CONTROL_MODE_VBR_BIT_KHR ) != 0 ? VK_VIDEO_ENCODE_RATE_CONTROL_MODE_VBR_BIT_KHR
                                                                                                                             : VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR };

        if ( ( mEncodeCapabilities.rateControlModes & mode ) == 0 ) {
            MKT_THROW_RUNTIME_ERROR( bitrate ? "This GPU's H.264 encoder cannot keep a bit rate." : "This GPU's H.264 encoder has no constant quality." );
        }

        auto &control{ mRateControl };
        control.mInfo = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_RATE_CONTROL_INFO_KHR };
        control.mInfo.rateControlMode = mode;

        if ( bitrate ) {
            const auto average{ eastl::min( mDescription.mBitrate, mEncodeCapabilities.maxBitrate ) };
            const bool variable{ mode == VK_VIDEO_ENCODE_RATE_CONTROL_MODE_VBR_BIT_KHR };

            control.mH264Layer = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_RATE_CONTROL_LAYER_INFO_KHR };
            control.mLayer = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_RATE_CONTROL_LAYER_INFO_KHR };
            control.mLayer.averageBitrate = average;
            control.mLayer.maxBitrate = variable ? eastl::min( average * kPeakBitrateRatio, mEncodeCapabilities.maxBitrate ) : average;
            control.mLayer.frameRateNumerator = mDescription.mFrameRate;
            control.mLayer.frameRateDenominator = 1;

            control.mH264 = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_RATE_CONTROL_INFO_KHR };
            control.mH264.flags = VK_VIDEO_ENCODE_H264_RATE_CONTROL_REGULAR_GOP_BIT_KHR | VK_VIDEO_ENCODE_H264_RATE_CONTROL_REFERENCE_PATTERN_FLAT_BIT_KHR;
            control.mH264.gopFrameCount = mDescription.mKeyFrameInterval;
            control.mH264.idrPeriod = mDescription.mKeyFrameInterval;
            control.mH264.temporalLayerCount = 1;

            control.mInfo.layerCount = 1;
            control.mInfo.virtualBufferSizeInMs = kVirtualBufferMilliseconds;
            control.mInfo.initialVirtualBufferSizeInMs = kInitialBufferMilliseconds;
        }
    }

    auto VideoEncoder::LinkRateControl() -> const VkVideoEncodeRateControlInfoKHR & {
        if ( mRateControl.mInfo.layerCount != 0 ) {
            mRateControl.mLayer.pNext = &mRateControl.mH264Layer;
            mRateControl.mInfo.pLayers = &mRateControl.mLayer;
            mRateControl.mInfo.pNext = &mRateControl.mH264;
        }

        return mRateControl.mInfo;
    }

    auto VideoEncoder::CreateSession() -> void {
        auto *device{ core::checked_cast<Device *>( mDevice ) };
        RequireVideoFormat( *device, mProfile, VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR | VK_IMAGE_USAGE_TRANSFER_DST_BIT );
        RequireVideoFormat( *device, mProfile, VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR );

        auto info{ initializers::VideoSessionCreateInfoKHR() };
        info.queueFamilyIndex = core::checked_cast<Queue *>( device->GetQueue( QueueType::eVideoEncode ) )->GetFamilyIndex();
        info.pVideoProfile = &mProfile;
        info.pictureFormat = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;
        info.referencePictureFormat = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;
        info.maxCodedExtent = mExtent;
        info.maxDpbSlots = kH264ReconstructionCount;
        info.maxActiveReferencePictures = 1;
        info.pStdHeaderVersion = &mCapabilities.stdHeaderVersion;

        MKT_VK_CHECK( vkCreateVideoSessionKHR( device->GetDevice(), &info, nullptr, &mSession ) );
        mSessionMemory = BindSessionMemory( *device, mSession );
    }

    // The same values WriteH264ParameterSets writes; here the driver writes them, with what it changes.
    auto VideoEncoder::CreateParameters() -> void {
        const auto device{ core::checked_cast<Device *>( mDevice )->GetDevice() };

        StdVideoH264SequenceParameterSetVui vui{};
        vui.flags.video_signal_type_present_flag = 1;
        vui.flags.color_description_present_flag = 1;
        vui.flags.timing_info_present_flag = 1;
        vui.flags.bitstream_restriction_flag = 1;
        vui.video_format = 5;// unspecified
        vui.colour_primaries = kH264ColorPrimaries;
        vui.transfer_characteristics = kH264Transfer;
        vui.matrix_coefficients = kH264Matrix;
        vui.num_units_in_tick = 1;
        vui.time_scale = mFormat.mFrameRate * 2;
        vui.max_dec_frame_buffering = 1;

        StdVideoH264SequenceParameterSet sps{};
        sps.flags.direct_8x8_inference_flag = 1;
        sps.flags.frame_mbs_only_flag = 1;
        sps.flags.frame_cropping_flag = mFormat.mCodedWidth != mFormat.mWidth || mFormat.mCodedHeight != mFormat.mHeight;
        sps.flags.vui_parameters_present_flag = 1;
        sps.profile_idc = STD_VIDEO_H264_PROFILE_IDC_HIGH;
        sps.level_idc = GetH264Level( static_cast<int>( mFormat.mLevel ) );
        sps.chroma_format_idc = STD_VIDEO_H264_CHROMA_FORMAT_IDC_420;
        sps.log2_max_frame_num_minus4 = kH264FrameNumberBits - 4;
        sps.pic_order_cnt_type = STD_VIDEO_H264_POC_TYPE_0;
        sps.log2_max_pic_order_cnt_lsb_minus4 = kH264PictureOrderBits - 4;
        sps.max_num_ref_frames = kH264ReconstructionCount - 1;
        sps.pic_width_in_mbs_minus1 = mFormat.mCodedWidth / kH264MacroblockSize - 1;
        sps.pic_height_in_map_units_minus1 = mFormat.mCodedHeight / kH264MacroblockSize - 1;
        sps.frame_crop_right_offset = ( mFormat.mCodedWidth - mFormat.mWidth ) / 2;
        sps.frame_crop_bottom_offset = ( mFormat.mCodedHeight - mFormat.mHeight ) / 2;
        sps.pSequenceParameterSetVui = &vui;

        StdVideoH264PictureParameterSet pps{};
        pps.flags.entropy_coding_mode_flag = mFormat.mCabac;
        pps.flags.transform_8x8_mode_flag = mFormat.mTransform8x8;
        pps.flags.deblocking_filter_control_present_flag = 1;

        VkVideoEncodeH264SessionParametersAddInfoKHR add{ .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_PARAMETERS_ADD_INFO_KHR };
        add.stdSPSCount = 1;
        add.pStdSPSs = &sps;
        add.stdPPSCount = 1;
        add.pStdPPSs = &pps;

        VkVideoEncodeH264SessionParametersCreateInfoKHR h264{ .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_PARAMETERS_CREATE_INFO_KHR };
        h264.maxStdSPSCount = 1;
        h264.maxStdPPSCount = 1;
        h264.pParametersAddInfo = &add;

        auto info{ initializers::VideoSessionParametersCreateInfoKHR() };
        info.pNext = &h264;
        info.videoSession = mSession;
        MKT_VK_CHECK( vkCreateVideoSessionParametersKHR( device, &info, nullptr, &mParameters ) );

        VkVideoEncodeH264SessionParametersGetInfoKHR h264Get{ .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_PARAMETERS_GET_INFO_KHR };
        h264Get.writeStdSPS = VK_TRUE;
        h264Get.writeStdPPS = VK_TRUE;

        VkVideoEncodeSessionParametersGetInfoKHR get{ .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_SESSION_PARAMETERS_GET_INFO_KHR };
        get.pNext = &h264Get;
        get.videoSessionParameters = mParameters;

        usize size{};
        MKT_VK_CHECK( vkGetEncodedVideoSessionParametersKHR( device, &get, nullptr, &size, nullptr ) );
        mParameterSets.resize( size );
        MKT_VK_CHECK( vkGetEncodedVideoSessionParametersKHR( device, &get, nullptr, &size, mParameterSets.data() ) );
        mParameterSets.resize( size );
    }

    auto VideoEncoder::CreateReconstructions() -> void {
        mReconstructions = Ref<VideoImageStorage>::New( mProfile, mExtent, kReconstructionUsage, kH264ReconstructionCount );
        static_cast<DeviceObject *>( mReconstructions.GetPtr() )->Initialize( mDevice );

        for ( u32 index{}; index < kH264ReconstructionCount; ++index ) {
            auto view{ initializers::ImageViewCreateInfo() };
            view.image = mReconstructions->GetImage();
            view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view.format = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;
            view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, index, 1 };
            MKT_VK_CHECK( vkCreateImageView( core::checked_cast<Device *>( mDevice )->GetDevice(), &view, nullptr, &mReconstructionViews[index] ) );
        }
    }

    auto VideoEncoder::CreateOutputs() -> void {
        auto *device{ core::checked_cast<Device *>( mDevice ) };

        // A coded picture is smaller than the picture itself: NV12 has 12 bits a pixel.
        const auto alignment{ eastl::max<usize>( mCapabilities.minBitstreamBufferSizeAlignment, 1 ) };
        const auto size{ ( usize{ mExtent.width } * mExtent.height * 3 / 2 + alignment - 1 ) / alignment * alignment };

        for ( u32 slot{}; slot < mDescription.mSlotCount; ++slot ) {
            mOutputs.push_back( device->CreateBuffer( BufferCreateDescription{}
                .SetName( "Encoded picture" )
                .SetByteSize( size )
                .SetHeapType( HeapType::eReadback )
                .SetCpuAccessType( AccessType::eRead )
                .SetResourceType( ResourceType::eRawBuffer_SRV )
                .SetBufferUsage( BufferUsageFlagsBits::VideoEncodeDestination ), mProfile ) );
        }

        VkQueryPoolVideoEncodeFeedbackCreateInfoKHR feedback{ .sType = VK_STRUCTURE_TYPE_QUERY_POOL_VIDEO_ENCODE_FEEDBACK_CREATE_INFO_KHR };
        feedback.pNext = &mProfile;
        feedback.encodeFeedbackFlags = VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BUFFER_OFFSET_BIT_KHR | VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BYTES_WRITTEN_BIT_KHR;

        VkQueryPoolCreateInfo info{ .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
        info.pNext = &feedback;
        info.queryType = VK_QUERY_TYPE_VIDEO_ENCODE_FEEDBACK_KHR;
        info.queryCount = mDescription.mSlotCount;
        MKT_VK_CHECK( vkCreateQueryPool( device->GetDevice(), &info, nullptr, &mFeedback ) );
    }

    auto VideoEncoder::Record( const VkCommandBuffer commands, const VideoEncodeSurface &picture, const u32 slot ) -> void {
        const auto order{ mSequence.Next() };
        const auto &previous{ mSequence.GetPrevious() };
        const auto type{ order.mIsKeyFrame ? STD_VIDEO_H264_PICTURE_TYPE_IDR : STD_VIDEO_H264_PICTURE_TYPE_P };

        // The previous picture was written on this queue, so ordering its use is up to us.
        VkImageMemoryBarrier2 reconstructions{ .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
        reconstructions.srcStageMask = VK_PIPELINE_STAGE_2_VIDEO_ENCODE_BIT_KHR;
        reconstructions.srcAccessMask = mStarted ? VK_ACCESS_2_VIDEO_ENCODE_WRITE_BIT_KHR : VK_ACCESS_2_NONE;
        reconstructions.dstStageMask = VK_PIPELINE_STAGE_2_VIDEO_ENCODE_BIT_KHR;
        reconstructions.dstAccessMask = VK_ACCESS_2_VIDEO_ENCODE_READ_BIT_KHR | VK_ACCESS_2_VIDEO_ENCODE_WRITE_BIT_KHR;
        reconstructions.oldLayout = mStarted ? VK_IMAGE_LAYOUT_VIDEO_ENCODE_DPB_KHR : VK_IMAGE_LAYOUT_UNDEFINED;
        reconstructions.newLayout = VK_IMAGE_LAYOUT_VIDEO_ENCODE_DPB_KHR;
        reconstructions.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        reconstructions.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        reconstructions.image = mReconstructions->GetImage();
        reconstructions.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, kH264ReconstructionCount };

        VkDependencyInfo dependency{ .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &reconstructions;
        vkCmdPipelineBarrier2( commands, &dependency );
        vkCmdResetQueryPool( commands, mFeedback, slot, 1 );

        // The slots of this coding scope: the picture this one is predicted from, and its own.
        eastl::array<StdVideoEncodeH264ReferenceInfo, kH264ReconstructionCount> references{};
        eastl::array<VkVideoEncodeH264DpbSlotInfoKHR, kH264ReconstructionCount> h264Slots{};
        eastl::array<VkVideoPictureResourceInfoKHR, kH264ReconstructionCount> resources{};
        eastl::array<VkVideoReferenceSlotInfoKHR, kH264ReconstructionCount> slots{};

        const auto describe{ [&]( u32 index, const H264PictureOrder &described ) {
            references[index].primary_pic_type = described.mIsKeyFrame ? STD_VIDEO_H264_PICTURE_TYPE_IDR : STD_VIDEO_H264_PICTURE_TYPE_P;
            references[index].FrameNum = described.mFrameNumber;
            references[index].PicOrderCnt = static_cast<i32>( described.mPictureOrderCount );

            h264Slots[index] = { .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_DPB_SLOT_INFO_KHR };
            h264Slots[index].pStdReferenceInfo = &references[index];

            resources[index] = initializers::VideoPictureResourceInfoKHR();
            resources[index].codedExtent = mExtent;
            resources[index].imageViewBinding = mReconstructionViews[described.mReconstruction];

            slots[index] = initializers::VideoReferenceSlotInfoKHR();
            slots[index].pNext = &h264Slots[index];
            slots[index].slotIndex = static_cast<i32>( described.mReconstruction );
            slots[index].pPictureResource = &resources[index];
        } };

        static constexpr u32 kOwnSlot{ 0 };
        static constexpr u32 kReferenceSlot{ 1 };
        describe( kOwnSlot, order );
        describe( kReferenceSlot, previous );

        // Its own slot holds nothing yet.
        auto scopeSlots{ slots };
        scopeSlots[kOwnSlot].slotIndex = -1;

        auto begin{ initializers::VideoBeginCodingInfoKHR() };
        begin.pNext = mStarted ? &LinkRateControl() : nullptr;
        begin.videoSession = mSession;
        begin.videoSessionParameters = mParameters;
        begin.referenceSlotCount = order.mIsKeyFrame ? 1 : kH264ReconstructionCount;
        begin.pReferenceSlots = scopeSlots.data();
        vkCmdBeginVideoCodingKHR( commands, &begin );

        if ( !mStarted ) {
            auto control{ initializers::VideoCodingControlInfoKHR() };
            control.pNext = &LinkRateControl();
            control.flags = VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR | VK_VIDEO_CODING_CONTROL_ENCODE_RATE_CONTROL_BIT_KHR;
            vkCmdControlVideoCodingKHR( commands, &control );
            mStarted = true;
        }

        const bool constantQuality{ mDescription.mRateControl == VideoRateControl::eConstantQuality };
        const auto quantizer{ eastl::clamp( static_cast<i32>( mDescription.mQuantizer ), mH264Capabilities.minQp, mH264Capabilities.maxQp ) };

        StdVideoEncodeH264SliceHeader header{};
        header.slice_type = order.mIsKeyFrame ? STD_VIDEO_H264_SLICE_TYPE_I : STD_VIDEO_H264_SLICE_TYPE_P;
        header.slice_qp_delta = static_cast<int8_t>( constantQuality && ( mH264Capabilities.stdSyntaxFlags & VK_VIDEO_ENCODE_H264_STD_SLICE_QP_DELTA_BIT_KHR ) != 0 ? quantizer - kDefaultQuantizer : 0 );
        header.disable_deblocking_filter_idc = STD_VIDEO_H264_DISABLE_DEBLOCKING_FILTER_IDC_ENABLED;

        VkVideoEncodeH264NaluSliceInfoKHR slice{ .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_NALU_SLICE_INFO_KHR };
        slice.constantQp = constantQuality ? quantizer : 0;
        slice.pStdSliceHeader = &header;

        StdVideoEncodeH264ReferenceListsInfo lists{};
        std::memset( lists.RefPicList0, STD_VIDEO_H264_NO_REFERENCE_PICTURE, sizeof( lists.RefPicList0 ) );
        std::memset( lists.RefPicList1, STD_VIDEO_H264_NO_REFERENCE_PICTURE, sizeof( lists.RefPicList1 ) );

        if ( !order.mIsKeyFrame ) {
            lists.RefPicList0[0] = static_cast<uint8_t>( order.mReference );
        }

        StdVideoEncodeH264PictureInfo standard{};
        standard.flags.IdrPicFlag = order.mIsKeyFrame;
        standard.flags.is_reference = 1;
        standard.idr_pic_id = static_cast<uint16_t>( order.mKeyFrameID );
        standard.primary_pic_type = type;
        standard.frame_num = order.mFrameNumber;
        standard.PicOrderCnt = static_cast<i32>( order.mPictureOrderCount );
        standard.pRefLists = &lists;

        VkVideoEncodeH264PictureInfoKHR h264{ .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_PICTURE_INFO_KHR };
        h264.naluSliceEntryCount = 1;
        h264.pNaluSliceEntries = &slice;
        h264.pStdPictureInfo = &standard;

        const auto &output{ mOutputs[slot] };
        auto source{ picture.GetImage() };

        VkVideoEncodeInfoKHR encode{ .sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_INFO_KHR };
        encode.pNext = &h264;
        encode.dstBuffer = output->GetNativeHandle( ObjectType::Vk_Buffer );
        encode.dstBufferRange = output->GetSizeBytes();
        encode.srcPictureResource = initializers::VideoPictureResourceInfoKHR();
        encode.srcPictureResource.codedExtent = mExtent;
        encode.srcPictureResource.imageViewBinding = source->GetNativeHandle( ObjectType::Vk_ImageView );
        encode.pSetupReferenceSlot = &slots[kOwnSlot];
        encode.referenceSlotCount = order.mIsKeyFrame ? 0 : 1;
        encode.pReferenceSlots = order.mIsKeyFrame ? nullptr : &slots[kReferenceSlot];

        vkCmdBeginQuery( commands, mFeedback, slot, 0 );
        vkCmdEncodeVideoKHR( commands, &encode );
        vkCmdEndQuery( commands, mFeedback, slot );

        auto end{ initializers::VideoEndCodingInfoKHR() };
        vkCmdEndVideoCodingKHR( commands, &end );

        // The CPU reads the bytes once the submission is done.
        VkBufferMemoryBarrier2 bytes{ .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2 };
        bytes.srcStageMask = VK_PIPELINE_STAGE_2_VIDEO_ENCODE_BIT_KHR;
        bytes.srcAccessMask = VK_ACCESS_2_VIDEO_ENCODE_WRITE_BIT_KHR;
        bytes.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
        bytes.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
        bytes.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        bytes.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        bytes.buffer = encode.dstBuffer;
        bytes.size = VK_WHOLE_SIZE;

        VkDependencyInfo hostDependency{ .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
        hostDependency.bufferMemoryBarrierCount = 1;
        hostDependency.pBufferMemoryBarriers = &bytes;
        vkCmdPipelineBarrier2( commands, &hostDependency );
    }

    auto VideoEncoder::ReadPicture( const u32 slot ) -> eastl::vector<ubyte> {
        // The feedback in the order of its flags, then the status.
        struct Feedback {
            u32 mOffset{};
            u32 mSize{};
            i32 mStatus{};
        };

        Feedback feedback{};
        const auto result{ vkGetQueryPoolResults( core::checked_cast<Device *>( mDevice )->GetDevice(), mFeedback, slot, 1, sizeof( feedback ), &feedback, sizeof( feedback ), VK_QUERY_RESULT_WITH_STATUS_BIT_KHR ) };

        if ( result != VK_SUCCESS || feedback.mStatus != VK_QUERY_RESULT_STATUS_COMPLETE_KHR ) {
            MKT_THROW_RUNTIME_ERROR( "The GPU could not encode a video picture." );
        }

        auto *buffer{ mOutputs[slot].GetPtr() };
        const auto *mapped{ static_cast<const ubyte *>( mDevice->Map( buffer ) ) };

        if ( !mapped ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot map an encoded video picture." );
        }

        eastl::vector<ubyte> bytes( mapped + feedback.mOffset, mapped + feedback.mOffset + feedback.mSize );
        mDevice->UnMap( buffer );
        return bytes;
    }

    auto VideoEncoder::CreateSurface() -> VideoSurfaceHandle {
        VideoSurfaceHandle surface{ Ref<VideoEncodeSurface>::New( mProfile, mExtent ) };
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
        if ( !mDevice ) {
            return;
        }

        auto *device{ core::checked_cast<Device *>( mDevice ) };

        for ( auto &view: mReconstructionViews ) {
            vkDestroyImageView( device->GetDevice(), view, nullptr );
            view = VK_NULL_HANDLE;
        }

        mReconstructions.Reset();
        mOutputs.clear();
        vkDestroyQueryPool( device->GetDevice(), mFeedback, nullptr );
        vkDestroyVideoSessionParametersKHR( device->GetDevice(), mParameters, nullptr );
        vkDestroyVideoSessionKHR( device->GetDevice(), mSession, nullptr );
        mFeedback = VK_NULL_HANDLE;
        mParameters = VK_NULL_HANDLE;
        mSession = VK_NULL_HANDLE;

        for ( const auto allocation: mSessionMemory ) {
            device->GetAllocator()->FreeMemory( allocation );
        }

        mSessionMemory.clear();
    }

    VideoEncoder::~VideoEncoder() {
        Destroy();
    }
}// namespace mikoto::renderer::vulkan
