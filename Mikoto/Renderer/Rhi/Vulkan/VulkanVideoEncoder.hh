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

#ifndef MIKOTO_RENDERER_VULKAN_VIDEO_ENCODER_HH
#define MIKOTO_RENDERER_VULKAN_VIDEO_ENCODER_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <vk_mem_alloc.h>
#include <volk.h>

#include <vk_video/vulkan_video_codec_h264std_encode.h>

#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/VideoEncoder.hh>
#include <Renderer/Rhi/Vulkan/VulkanVideoSession.hh>

namespace mikoto::renderer::vulkan {

    /** An NV12 picture to encode. */
    class VideoEncodeSurface final : public rhi::IVideoSurface {
    public:
        /** @param profile Has to live until the surface is initialized. */
        VideoEncodeSurface( const VkVideoProfileInfoKHR &profile, VkExtent2D extent );

        MKT_NODISCARD auto GetImage() const -> rhi::TextureHandle override;
        // The planes are written by copies, which address them through the image.
        MKT_NODISCARD auto GetLumaImage() const -> rhi::TextureHandle override;
        MKT_NODISCARD auto GetChromaImage() const -> rhi::TextureHandle override;

        MKT_NODISCARD auto GetNativeImage() const -> VkImage;

        ~VideoEncodeSurface() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        core::Ref<VideoImageStorage> mStorage{};
        rhi::TextureHandle mImage{};
        VkExtent2D mExtent{};
    };

    class VideoEncoder final : public rhi::IVideoEncoder {
    public:
        explicit VideoEncoder( const rhi::VideoEncoderDescription &description );

        /** Records one picture into a command buffer of the encode queue. */
        auto Record( VkCommandBuffer commands, const VideoEncodeSurface &picture, core::u32 slot ) -> void;

        MKT_NODISCARD auto CreateSurface() -> rhi::VideoSurfaceHandle override;
        MKT_NODISCARD auto GetParameterSets() const -> eastl::span<const core::ubyte> override;
        MKT_NODISCARD auto ReadPicture( core::u32 slot ) -> eastl::vector<core::ubyte> override;

        MKT_NODISCARD auto GetSlotCount() const -> core::u32;

        ~VideoEncoder() override;

    private:
        // [Internal types]

        // The rate control as the session was told, which every coding scope repeats.
        struct RateControl {
            VkVideoEncodeRateControlInfoKHR mInfo{};
            VkVideoEncodeH264RateControlInfoKHR mH264{};
            VkVideoEncodeRateControlLayerInfoKHR mLayer{};
            VkVideoEncodeH264RateControlLayerInfoKHR mH264Layer{};
        };

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto QueryCapabilities() -> void;
        auto CreateSession() -> void;
        auto CreateParameters() -> void;
        auto CreateReconstructions() -> void;
        auto CreateOutputs() -> void;

        /** Points the chain at itself; the structures move with the encoder. */
        MKT_NODISCARD auto LinkRateControl() -> const VkVideoEncodeRateControlInfoKHR &;

    private:
        rhi::VideoEncoderDescription mDescription{};
        rhi::H264StreamFormat mFormat{};
        rhi::H264Sequence mSequence;

        // What the device can do with this profile.
        VkVideoProfileInfoKHR mProfile{};
        VkVideoEncodeH264ProfileInfoKHR mH264Profile{};
        VkVideoCapabilitiesKHR mCapabilities{};
        VkVideoEncodeCapabilitiesKHR mEncodeCapabilities{};
        VkVideoEncodeH264CapabilitiesKHR mH264Capabilities{};
        RateControl mRateControl{};

        VkExtent2D mExtent{};
        VkVideoSessionKHR mSession{};
        VkVideoSessionParametersKHR mParameters{};
        eastl::vector<VmaAllocation> mSessionMemory{};
        eastl::vector<core::ubyte> mParameterSets{};

        // The pictures later ones are predicted from: layers of one image, which every device takes.
        core::Ref<VideoImageStorage> mReconstructions{};
        eastl::array<VkImageView, rhi::kH264ReconstructionCount> mReconstructionViews{};

        // Per slot: the coded bytes, and a query that says how many.
        eastl::vector<rhi::BufferHandle> mOutputs{};
        VkQueryPool mFeedback{};

        bool mStarted{};
    };
}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_VULKAN_VIDEO_ENCODER_HH
