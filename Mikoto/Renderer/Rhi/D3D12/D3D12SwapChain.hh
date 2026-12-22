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

#ifndef MIKOTO_RENDERER_RHI_D3D12_D3D12_SWAP_CHAIN_HH
#define MIKOTO_RENDERER_RHI_D3D12_D3D12_SWAP_CHAIN_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Platform.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>
#include <Platform/Window.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Rhi/SwapChain.hh>
#include <Renderer/Rhi/Types.hh>

#if defined(MIKOTO_PLATFORM_WINDOWS)

#include <Platform/Windows/Windows.hh>

#include <directx/d3d12.h>
#include <directx/d3dx12.h>
#include <dxgi1_6.h>
#include <wrl.h>

#include <Renderer/Rhi/D3D12/Direct3D12Libraries.hh>

namespace mikoto::renderer::d3d12 {

    class SwapChain final : public rhi::DeviceObject {
    public:
        explicit SwapChain(platform::IWindow* window, Microsoft::WRL::ComPtr<IDXGIFactory4> mDxgiFactory);

        using renderer::rhi::DeviceObject::Initialize;

        DISABLE_COPY_AND_MOVE_FOR( SwapChain );

        auto Present() -> void;

        /** Resize after GPU completion and release of caller-owned back-buffer references. */
        auto OnResize( core::u32 width, core::u32 height ) -> void;
        auto SetRefreshRate( rhi::RefreshRate type ) -> void;

        MKT_NODISCARD auto GetWidth() const -> core::u32;
        MKT_NODISCARD auto GetHeight() const -> core::u32;

        MKT_NODISCARD auto GetCurrentBackBufferImage() const -> rhi::TextureHandle;

        MKT_NODISCARD auto GetFormat() const -> rhi::Format;

        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) -> rhi::Object override;
        MKT_NODISCARD auto GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object override;

        ~SwapChain() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

    private:
        platform::IWindow* mWindow{ nullptr };

        core::u32 mWidth{ 0u };
        core::u32 mHeight{ 0u };

        rhi::Format mFormat{ rhi::Format::eBGRA8_UNORM };
        rhi::RefreshRate mRefreshRate{ rhi::RefreshRate::eUnlimited };

        eastl::vector<rhi::TextureHandle> mBackBufferImages{};

        D3D12_RECT mSurfaceSize{};
        D3D12_VIEWPORT mViewportDescription{};

        Microsoft::WRL::ComPtr<IDXGISwapChain4> mSwapChain{};
        Microsoft::WRL::ComPtr<IDXGIFactory4> mDxgiFactory{};
    };

    using D3D12SwapChainHandle = core::Ref<SwapChain>;

}// namespace mikoto

#endif

#endif// MIKOTO_RENDERER_RHI_D3D12_D3D12_SWAP_CHAIN_HH

