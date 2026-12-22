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

#ifndef MIKOTO_IMGUI_IMGUI_VULKAN_BACKEND_HH
#define MIKOTO_IMGUI_IMGUI_VULKAN_BACKEND_HH

#include <EASTL/memory.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <volk.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Vulkan/VulkanDevice.hh>

#include <ImGui/ImGuiService.hh>

namespace mikoto::imgui {

    // Since Mikoto defaults to 1.3
    // ImGuiVulkanBackend will be using Dynamic Rendering by default
    // (already supported by ImGui in its latest versions)

    class ImGuiVulkanBackend final : public ImGuiBackend {
    public:
        explicit ImGuiVulkanBackend( const ImGuiBackendCreateInfo& createInfo );

        auto Init() -> void override;
        auto Shutdown() -> void override;

        auto EndFrame() -> void override;
        auto BeginFrame() -> void override;

        MKT_NODISCARD auto GetFinalComposition() -> renderer::rhi::TextureHandle override;

        MKT_NODISCARD auto ConstructImGuiTextureID( renderer::rhi::TextureHandle texture ) -> ImTextureID override;
        MKT_NODISCARD auto ConstructImGuiTextureID( const renderer::rhi::ITexture* texture ) -> ImTextureID override;

    private:
        // [Internal types]

        // Descriptors travel with the sampled texture. Owning the pool as well
        // keeps delayed releases independent of the ImGui context's lifetime.
        class TexturePool final : public renderer::rhi::DeviceObject {
        public:
            using renderer::rhi::DeviceObject::Initialize;

            ~TexturePool() override;

        public:
            VkDescriptorPool mPool{};
            std::mutex mMutex{};

        private:
            // [Internal usage]
            auto Destroy() -> void override;
            auto Initialize() -> void override;
        };

        class TextureBinding final : public renderer::rhi::DeviceObject {
        public:
            using renderer::rhi::DeviceObject::Initialize;
            TextureBinding( renderer::rhi::TextureHandle texture, core::Ref<TexturePool> pool );

            ~TextureBinding() override;

        public:
            VkDescriptorSet mDescriptorSet{};

        private:
            // [Internal usage]
            auto Destroy() -> void override;
            auto Initialize() -> void override;

        private:
            core::Ref<TexturePool> mPool{};
            renderer::rhi::TextureHandle mTexture{};
            renderer::rhi::SamplerHandle mSampler{};
        };

        struct ImGuiTextIDInfo {
            core::Ref<TextureBinding> mBinding{};
            bool mUsedThisFrame{};
            core::u64 mLastUse{};
        };

    private:
        // [Internal usage]
        auto CreateImages() -> void;
        auto InitImGuiForVulkan() -> void;

        auto RecordViewportState() -> void;
        auto RecordRenderCommands() -> void;

    private:
        VkExtent3D mDimensions{ 2560, 1440, 1 };

        renderer::rhi::TextureHandle mColorImage{};
        renderer::rhi::TextureHandle mDepthImage{};
        renderer::rhi::CommandListHandle mCommandList{};

        core::u64 mSubmissionValue{ 0 };
        renderer::rhi::FenceHandle mSubmissionFence{};
        eastl::vector<ImGuiTextIDInfo> mRetiredTextureBindings{};

        ankerl::unordered_dense::map<const renderer::rhi::ITexture*, ImGuiTextIDInfo> mImGuiSets{};

        core::Ref<TexturePool> mTexturePool{};
    };
}// namespace Mikoto

#endif// MIKOTO_IMGUI_IMGUI_VULKAN_BACKEND_HH
