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

#ifndef MIKOTO_RENDERER_RHI_D3D11_D3D11_SWAP_CHAIN_HH
#define MIKOTO_RENDERER_RHI_D3D11_D3D11_SWAP_CHAIN_HH

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>
#include <Core/ReferenceCounted.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/SwapChain.hh>

#if defined(MIKOTO_PLATFORM_WINDOWS)

#include <Platform/Windows/Windows.hh>

#include <d3d11.h>
#include <dxgi1_3.h>
#include <wrl.h>

namespace mikoto::renderer::d3d11 {

    /** D3D11 always draws to buffer 0: DXGI rotates the images behind it. */
    class SwapChain final : public rhi::ISwapChain {
    public:
        explicit SwapChain( const rhi::SwapChainDescription& description );

        using renderer::rhi::DeviceObject::Initialize;

        MKT_NODISCARD auto AcquireNextImage() -> rhi::SwapChainStatus override;
        MKT_NODISCARD auto Present() -> rhi::SwapChainStatus override;

        auto OnResize( const rhi::Extent2D& dimensions ) -> void override;
        auto SetPresentMode( rhi::PresentMode presentMode ) -> void override;

        MKT_NODISCARD auto GetExtent() const -> rhi::Extent2D override;
        MKT_NODISCARD auto GetImageFormat() const -> rhi::Format override;
        MKT_NODISCARD auto GetPresentMode() const -> rhi::PresentMode override;
        MKT_NODISCARD auto GetBackBufferCount() const -> core::u32 override;
        MKT_NODISCARD auto GetCurrentBackBufferIndex() const -> core::u32 override;
        MKT_NODISCARD auto GetCurrentBackBuffer() const -> rhi::TextureHandle override;
        MKT_NODISCARD auto GetBackBuffer( core::usize imageIndex ) const -> rhi::TextureHandle override;

        ~SwapChain() override;

    private:
        // [Internal constants]

        // The flip model DXGI presents with needs two.
        static constexpr core::u32 kMinBackBufferCount{ 2 };

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto CreateBackBuffer() -> void;

    private:
        rhi::SwapChainDescription mDescription{};
        rhi::TextureHandle mImage{};

        Microsoft::WRL::ComPtr<IDXGISwapChain1> mSwapChain{};
    };

    using D3D11SwapChainHandle = core::Ref<SwapChain>;

}// namespace mikoto::renderer::d3d11

#endif

#endif// MIKOTO_RENDERER_RHI_D3D11_D3D11_SWAP_CHAIN_HH
