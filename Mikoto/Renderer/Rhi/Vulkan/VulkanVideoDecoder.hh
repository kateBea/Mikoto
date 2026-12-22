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

#ifndef MIKOTO_RENDERER_VULKAN_VIDEO_DECODER_HH
#define MIKOTO_RENDERER_VULKAN_VIDEO_DECODER_HH

#include <vk_mem_alloc.h>
#include <volk.h>

#include <vk_video/vulkan_video_codec_h264std_decode.h>

#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/VideoDecoder.hh>

#include <MediaPlayer/Video/H264Parser.hh>

namespace mikoto::renderer::vulkan {

    class VideoImageStorage final : public rhi::DeviceObject {
    public:
        VideoImageStorage( const VkVideoProfileInfoKHR &profile, VkExtent2D extent, VkImageUsageFlags usage );

        MKT_NODISCARD auto GetImage() const -> VkImage;

        ~VideoImageStorage() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        VkVideoDecodeH264ProfileInfoKHR mH264Profile{};
        VkVideoProfileInfoKHR mProfile{};
        VkImageCreateInfo mImageInfo{};
        VkImage mImage{};
        VkDeviceMemory mMemory{};
    };

    class VideoSurface final : public rhi::IVideoSurface {
    public:
        VideoSurface( const VkVideoProfileInfoKHR &profile, VkExtent2D extent, bool reference, bool coincident );

        MKT_NODISCARD auto GetImage() const -> rhi::TextureHandle override;
        MKT_NODISCARD auto GetLumaImage() const -> rhi::TextureHandle override;
        MKT_NODISCARD auto GetChromaImage() const -> rhi::TextureHandle override;

        ~VideoSurface() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        rhi::TextureHandle mImage{};
        rhi::TextureHandle mLumaImage{};
        rhi::TextureHandle mChromaImage{};

        core::Ref<VideoImageStorage> mStorage{};

        VkExtent2D mExtent{};
        VkImageUsageFlags mUsage{};

        bool mSampled{};
    };

    class VideoDecoder final : public rhi::IVideoDecoder {
    public:
        explicit VideoDecoder( const rhi::VideoDecoderDescription &description );

        MKT_NODISCARD auto GetDpbSlotCount() const -> core::u32 override;
        MKT_NODISCARD auto GetMaxReferences() const -> core::u32 override;
        MKT_NODISCARD auto CreateSurface( bool reference ) -> rhi::VideoSurfaceHandle override;

        MKT_NODISCARD auto UsesCoincidentOutput() const -> bool override;

        MKT_NODISCARD auto GetSession() const -> VkVideoSessionKHR;

        MKT_NODISCARD auto GetExtent() const -> VkExtent2D;
        MKT_NODISCARD auto GetParameters() const -> VkVideoSessionParametersKHR;

        MKT_NODISCARD auto GetBitstreamLayout() const -> rhi::VideoBitstreamLayout override;
        MKT_NODISCARD auto CreateBitstream( eastl::span<const core::ubyte> bytes ) -> rhi::BufferHandle override;

        MKT_NODISCARD auto MatchesConfiguration( const mediaplayer::H264Picture &picture ) const -> bool;

        ~VideoDecoder() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        core::Ref<mediaplayer::H264Picture> mConfiguration{};

        VkVideoSessionKHR mSession{};

        VkVideoProfileInfoKHR mProfile{};
        VkVideoCapabilitiesKHR mCapabilities{};
        VkVideoSessionParametersKHR mParameters{};
        VkVideoDecodeH264ProfileInfoKHR mH264Profile{};
        VkVideoDecodeCapabilitiesKHR mDecodeCapabilities{};
        VkVideoDecodeH264CapabilitiesKHR mH264Capabilities{};

        eastl::vector<VmaAllocation> mSessionMemory{};

        VkExtent2D mExtent{};
        core::u32 mMaxReferences{};
        core::u32 mDpbSlotCount{};

        bool mIsCoincident{};
    };
}// namespace mikoto::renderer::vulkan

#endif
