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

#ifndef MIKOTO_RENDERER_CORE_CANVAS_RENDERER_HH
#define MIKOTO_RENDERER_CORE_CANVAS_RENDERER_HH

#include <future>

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/Renderer.hh>
#include <Renderer/Gui/Canvas.hh>
#include <Renderer/Gui/CanvasPainter.hh>
#include <Renderer/Gui/CanvasStream.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::renderer {

    /** Which part of a canvas a picture shows, and how large. */
    struct CanvasPicture {
        core::uint2 mSize{};          /**< of the picture, in pixels */
        core::float2 mRootSize{};     /**< of the canvas, in its own pixels ( Canvas::GetLayoutSize ) */
        core::float2 mOrigin{};       /**< the canvas's top left corner on the picture */
        core::f32 mScale{ 1.0f };     /**< picture pixels for one canvas pixel */

        core::float4 mSurroundings{ 0.0f, 0.0f, 0.0f, 1.0f };
        core::float4 mBackdrop{ 0.0f, 0.0f, 0.0f, 1.0f }; /**< behind the widgets */
    };

    /** Draws one canvas without a scene, for the editor: as a game shows it, sharp at any size. */
    class CanvasRenderer final : public IRenderer {
    public:
        explicit CanvasRenderer( eastl::string_view name );

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        /** Draws the canvas now. Its first pictures wait for the shaders. */
        auto Render( const Canvas &canvas, const CanvasPicture &picture ) -> void;

        /** The last picture, in the top left corner of an image that can be larger. None before the first. */
        MKT_NODISCARD auto GetImage() const -> rhi::TextureHandle;
        MKT_NODISCARD auto GetImageSize() const -> core::uint2;

        /** Whether this graphics API draws canvases. */
        MKT_NODISCARD static auto IsSupported() -> bool;

        ~CanvasRenderer() override;

    private:
        // [Internal types]
        struct View;

    private:
        // [Internal usage]
        auto CreateView( const core::uint2 &size ) -> void;
        auto Upload( TransferContext &context, View &view ) -> void;
        auto Draw( RasterContext &context, const View &view ) const -> void;

    private:
        eastl::string mName{};
        core::u32 mGpuView{};

        const Canvas *mCanvas{}; /**< during Render only */
        CanvasPicture mPicture{};
        CanvasPainter mPainter{};

        eastl::unique_ptr<View> mView{};
        eastl::unique_ptr<View> mNextView{}; /**< until its shaders are ready */
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_CANVAS_RENDERER_HH
