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

#ifndef MIKOTO_RENDERER_RHI_OPENGL_OPENGL_SWAP_CHAIN_HH
#define MIKOTO_RENDERER_RHI_OPENGL_OPENGL_SWAP_CHAIN_HH

#include <Renderer/Rhi/SwapChain.hh>

namespace mikoto::platform {
    class IOpenGLWindowContext;
}

namespace mikoto::renderer::opengl {

    // GL has no window images to draw to through the RHI. This is one offscreen image of the
    // window's size; Present copies it to the window's framebuffer and swaps.
    class SwapChain final : public renderer::rhi::ISwapChain {
    public:
        explicit SwapChain( const renderer::rhi::SwapChainDescription &desc );

        MKT_NODISCARD auto AcquireNextImage() -> renderer::rhi::SwapChainStatus override;
        MKT_NODISCARD auto Present() -> renderer::rhi::SwapChainStatus override;

        auto SetPresentMode( renderer::rhi::PresentMode mode ) -> void override;
        auto OnResize( const renderer::rhi::Extent2D &dimensions ) -> void override;

        MKT_NODISCARD auto GetExtent() const -> renderer::rhi::Extent2D override;
        MKT_NODISCARD auto GetBackBufferCount() const -> core::u32 override;
        MKT_NODISCARD auto GetImageFormat() const -> renderer::rhi::Format override;
        MKT_NODISCARD auto GetPresentMode() const -> renderer::rhi::PresentMode override;
        MKT_NODISCARD auto GetCurrentBackBufferIndex() const -> core::u32 override;
        MKT_NODISCARD auto GetCurrentBackBuffer() const -> renderer::rhi::TextureHandle override;
        MKT_NODISCARD auto GetBackBuffer( core::usize index ) const -> renderer::rhi::TextureHandle override;

        ~SwapChain() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto MakeCurrent() -> void;

    private:
        core::u32 mFramebuffer{};
        platform::IOpenGLWindowContext *mContext{};

        renderer::rhi::TextureHandle mImage{};
        renderer::rhi::SwapChainDescription mDesc{};
    };
}// namespace mikoto::renderer::opengl

#endif// MIKOTO_RENDERER_RHI_OPENGL_OPENGL_SWAP_CHAIN_HH
