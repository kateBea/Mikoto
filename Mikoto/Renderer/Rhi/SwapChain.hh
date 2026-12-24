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

#ifndef MIKOTO_RENDERER_RHI_SWAP_CHAIN_HH
#define MIKOTO_RENDERER_RHI_SWAP_CHAIN_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Resource.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Rhi/DeviceObject.hh>

namespace mikoto::platform {
    class IWindowSurface;
}

namespace mikoto::renderer::rhi {

    /** How presentation is paced. A mode the window system lacks falls back to the next one it has. */
    enum struct PresentMode : core::i32 {
        /** As soon as the image is done; it may tear. */
        eTearing,
        
        /** Not limited to the refresh rate, without tearing where the system allows it. */
        eLowLatency,
        
        /** One image per refresh. */
        eVSync,
        
        /** Like eVSync, but a late image is shown at once. */
        eVSyncAdaptive
    };

    /** Whether there is an image to draw into. */
    enum struct SwapChainStatus : core::u8 {
        eReady,

        /** The window changed: call OnResize, then try again. */
        eOutOfDate,
        
        /** The window is minimized: there is nothing to draw to. */
        eUnavailable
    };

    /**
     * Describes the presentation images of a window.
     */
    struct SwapChainDescription {
        // The window outlives the swap chain.
        platform::IWindowSurface* mWindow{};
        PresentMode mPresentMode{ PresentMode::eVSync };

        // A request; the window system may need more.
        core::u32 mBackBufferCount{ 2 };
        Format mFormat{ Format::eBGRA8_UNORM };
        ColorSpace mColorSpace{ ColorSpace::eSrgbNonlinear };

        // Zero takes the window's size.
        Extent2D mDimension{};
        eastl::string mName{};
    };

    /**
     * The images of one window, and the order they are drawn and shown in.
     *
     * Each frame: AcquireNextImage, record into GetCurrentBackBuffer, submit with
     * SubmitInfo::AddAcquireWait and SubmitInfo::AddPresentSignal, then Present.
     * An acquired image has to be submitted and presented; it cannot be given back.
     */
    class ISwapChain : public DeviceObject {
    public:
        /**
         * Moves to the next image. The swap chain keeps its index.
         *
         * @returns eReady when GetCurrentBackBuffer may be drawn to.
         */
        MKT_NODISCARD virtual auto AcquireNextImage() -> SwapChainStatus = 0;

        /**
         * Shows the current image once the submission that signals it is done.
         *
         * @returns eOutOfDate when the next frame has to resize first.
         */
        MKT_NODISCARD virtual auto Present() -> SwapChainStatus = 0;

        /**
         * Recreates presentation images for @p dimensions.
         * The device is idle, and the caller holds no back buffer.
         *
         * @param dimensions New size in pixels.
         */
        virtual auto OnResize( const Extent2D& dimensions ) -> void = 0;

        /**
         * Selects how presentation is synchronized with the display.
         *
         * @param presentMode Requested presentation mode.
         */
        virtual auto SetPresentMode( PresentMode presentMode ) -> void = 0;

        /**
         * Returns the format of presentation images.
         *
         * @returns The presentation-image format.
         */
        MKT_NODISCARD virtual auto GetImageFormat() const -> Format = 0;

        /**
         * Returns the size of the presentation images.
         *
         * @returns The size in pixels.
         */
        MKT_NODISCARD virtual auto GetExtent() const -> Extent2D = 0;

        /**
         * Returns how presentation is paced.
         *
         * @returns The requested presentation mode.
         */
        MKT_NODISCARD virtual auto GetPresentMode() const -> PresentMode = 0;

        /**
         * Returns the image of the last successful AcquireNextImage.
         *
         * @returns The current back buffer.
         */
        MKT_NODISCARD virtual auto GetCurrentBackBuffer() const -> TextureHandle = 0;

        /**
         * Returns the index of the last successful AcquireNextImage.
         *
         * @returns The current back buffer's index.
         */
        MKT_NODISCARD virtual auto GetCurrentBackBufferIndex() const -> core::u32 = 0;

        /**
         * Returns the back buffer at @p imageIndex.
         *
         * @param imageIndex Back-buffer index.
         * @returns The requested back buffer.
         */
        MKT_NODISCARD virtual auto GetBackBuffer( core::usize imageIndex) const -> TextureHandle = 0;

        /**
         * Returns the number of presentation back buffers.
         *
         * @returns The number of back buffers.
         */
        MKT_NODISCARD virtual auto GetBackBufferCount() const -> core::u32 = 0;

        /**
         * Destroys the swap chain.
         */
        ~ISwapChain() override = default;
    };

    using SwapChainHandle = core::Ref<ISwapChain>;
}

#endif// MIKOTO_RENDERER_RHI_SWAP_CHAIN_HH

