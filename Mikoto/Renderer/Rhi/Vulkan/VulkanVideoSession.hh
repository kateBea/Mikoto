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

#ifndef MIKOTO_RENDERER_VULKAN_VIDEO_SESSION_HH
#define MIKOTO_RENDERER_VULKAN_VIDEO_SESSION_HH

#include <EASTL/vector.h>

#include <vk_mem_alloc.h>
#include <volk.h>

#include <vk_video/vulkan_video_codec_h264std.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/GpuMemory.hh>
#include <Renderer/Rhi/DeviceObject.hh>

namespace mikoto::renderer::vulkan {

    class Device;

    /** What the decoder and the encoder share: an NV12 image made for one video profile. */
    class VideoImageStorage final : public rhi::DeviceObject {
    public:
        /** @param profile Has to live until the image is initialized. */
        VideoImageStorage( const VkVideoProfileInfoKHR &profile, VkExtent2D extent, VkImageUsageFlags usage, core::u32 layers = 1 );

        MKT_NODISCARD auto GetImage() const -> VkImage;

        ~VideoImageStorage() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto BindMemory() -> void;

    private:
        const VkVideoProfileInfoKHR *mProfile{};
        VkImageCreateInfo mImageInfo{};
        VkImage mImage{};

        // One of the two: a block, or memory of its own where the driver insists on it.
        rhi::GpuMemoryBlockHandle mMemory{};
        VmaAllocation mDedicatedMemory{};
    };

    /** H.264's level as Vulkan names it; @p level is ten times the level. */
    MKT_NODISCARD auto GetH264Level( int level ) -> StdVideoH264LevelIdc;

    /** @throws core::RuntimeException Without optimal NV12 images of this profile and usage. */
    auto RequireVideoFormat( Device &device, const VkVideoProfileInfoKHR &profile, VkImageUsageFlags usage ) -> void;

    /** Allocates and binds the memory a new session asks for. It has to outlive the session. */
    MKT_NODISCARD auto BindSessionMemory( Device &device, VkVideoSessionKHR session ) -> eastl::vector<rhi::GpuMemoryBlockHandle>;
}// namespace mikoto::renderer::vulkan

#endif// MIKOTO_RENDERER_VULKAN_VIDEO_SESSION_HH
