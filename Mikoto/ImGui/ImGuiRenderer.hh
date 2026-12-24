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

#ifndef MIKOTO_IMGUI_IMGUI_RENDERER_HH
#define MIKOTO_IMGUI_IMGUI_RENDERER_HH

#include <SDL3/SDL_video.h>

#include <imgui.h>

#include <ankerl/unordered_dense.h>

#include <EASTL/functional.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <ImGui/CurveFontLoader.hh>

#include <Platform/Window.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::imgui {

    /** How an image is enlarged: smoothly, or with visible pixels. */
    enum class ImageSampler : core::u8 {
        eLinear,
        ePoint,
    };

    /** The part of a texture a panel shows. The shaders use the same numbers. */
    enum class ImageChannels : core::u8 {
        eAll,
        eRed,
        eGreen,
        eBlue,
        eAlpha,
        eOpaqueColor, /**< the colour without its opacity */
    };

    /** How an image is sampled, and which of its channels show. */
    struct ImageOptions {
        ImageSampler mSampler{ ImageSampler::eLinear };
        ImageChannels mChannels{ ImageChannels::eAll };

        auto operator==( const ImageOptions & ) const -> bool = default;
    };

    /** Where a custom drawing may draw, in pixels of the window's image. */
    struct DrawArea {
        renderer::rhi::Rect mClip{};
        core::float2 mTargetSize{};
    };

    using DrawTask = eastl::function<void( renderer::RasterContext &, const DrawArea & )>;

    /** Where the interface is drawn, and with which device. */
    struct ImGuiRendererCreateInfo {
        platform::IWindow *mWindow{};
        renderer::rhi::IGpuDevice *mDevice{};
    };

    /** One of ImGui's windows, which its SDL backend opens and closes. */
    class ViewportWindow final : public platform::IWindowSurface, private platform::IOpenGLWindowContext {
    public:
        /** Registers the window for presenting; one that can't be stays blank. */
        explicit ViewportWindow( SDL_Window *window );

        /** Stops presenting to it. Needed before the SDL window goes. */
        auto Close() -> void;

        auto SetTarget( renderer::rhi::TextureHandle target ) -> void;

        /** The image drawn for this window. */
        MKT_NODISCARD auto GetTarget() const -> const renderer::rhi::TextureHandle &;

        MKT_NODISCARD auto IsClosed() const -> bool;
        MKT_NODISCARD auto CanPresent() const -> bool;

        MKT_NODISCARD auto GetWidth() const -> core::i32 override;
        MKT_NODISCARD auto GetHeight() const -> core::i32 override;
        MKT_NODISCARD auto IsMinimized() const -> bool override;

        MKT_NODISCARD auto GetOpenGLContext() -> platform::IOpenGLWindowContext * override;
        MKT_NODISCARD auto GetNativeWindow() const -> eastl::any override;
        MKT_NODISCARD auto GetSystemHandle() const -> void * override;

    private:
        // [Internal usage]

        // The main window's context, drawing to this one: textures and framebuffers stay its own.
        MKT_NODISCARD auto MakeCurrent() -> bool override;
        MKT_NODISCARD auto SwapBuffers() -> bool override;
        MKT_NODISCARD auto SetSwapInterval( core::i32 interval ) -> bool override;
        MKT_NODISCARD auto GetProcAddress( core::cstr name ) const -> Proc override;

        MKT_NODISCARD auto GetSize() const -> glm::ivec2;

    private:
        SDL_Window *mWindow{};// null once closed
        SDL_GLContext mContext{};// null on the other APIs
        renderer::rhi::TextureHandle mTarget{};
        bool mIsRegistered{};// with the RenderContext
    };

    /**
     * Draws ImGui with the engine's frame graph and shaders, for every graphics API: the main window's
     * panels into GetImage, and those dragged out of it into windows of their own.
     *
     * Where the device has bindless textures, letters are drawn from their curves ( CurveFontLoader );
     * elsewhere they come from ImGui's atlas.
     */
    class ImGuiRenderer final : public core::INonCopyable, public core::INonMoveable {
    public:
        /** Needs ImGui's context, before any font is added to it. */
        explicit ImGuiRenderer( const ImGuiRendererCreateInfo &createInfo );

        /** Draws what ImGui::Render prepared, and opens and closes ImGui's other windows. */
        auto Render() -> void;

        /** Lets a widget draw with the frame graph's context, in order with ImGui's own shapes. */
        auto AddDrawTask( ImDrawList &list, DrawTask task ) -> void;

        /** The name ImGui knows a texture by until the next Render. The texture is ready to be sampled then. */
        MKT_NODISCARD auto GetTextureID( const renderer::rhi::TextureHandle &texture, const ImageOptions &options = {} ) -> ImTextureID;

        /** The main window's finished image. */
        MKT_NODISCARD auto GetImage() const -> renderer::rhi::TextureHandle;

        /** GPU time of the last measured frame's drawing; zero when unsupported. */
        MKT_NODISCARD auto GetGpuMilliseconds() const -> core::f64;

        /** Closes the other windows. ImGui's context is still there. */
        ~ImGuiRenderer();

    private:
        // [Internal types]
        struct Image {
            renderer::rhi::TextureHandle mTexture{};
            ImageOptions mOptions{};
        };

        // A window to draw, with its place in the shared buffers.
        struct View {
            const ImDrawData *mData{};
            renderer::rhi::TextureHandle mTarget{};
            renderer::FGTextureHandle mImport{};
            core::u32 mFirstIndex{};
        };

        // A texture some frame in flight may still read.
        struct TextureUse {
            renderer::rhi::TextureHandle mTexture{};
            core::u64 mLastFrame{};
        };

    private:
        // [Internal usage]
        auto BuildGraph() -> void;
        auto DescribePipeline() const -> renderer::FGPipelineDescription;

        auto UpdateAtlas( const ImDrawData &data ) -> void;
        auto AddView( const ImDrawData *data, renderer::rhi::TextureHandle target ) -> void;
        auto CollectGeometry() -> void;
        auto CollectWindows() -> void;

        auto Upload( renderer::TransferContext &context ) -> void;
        auto DrawView( renderer::RasterContext &context, const View &view ) -> void;
        auto DrawCommand( renderer::RasterContext &context, const View &view, const Image &image, const renderer::rhi::Rect &clip, core::u32 count, core::u32 firstIndex ) -> void;

        // Keeps a texture until no frame in flight reads it.
        auto Use( const renderer::rhi::TextureHandle &texture ) -> void;
        auto ReleaseUnusedTextures() -> void;

        // Gives ImGui's new windows theirs and drops the closed ones.
        auto UpdateWindows() -> void;

        MKT_NODISCARD auto CreateTarget( core::u32 width, core::u32 height ) const -> renderer::rhi::TextureHandle;
        MKT_NODISCARD auto FindImage( const ImDrawCmd &command ) const -> Image;
        MKT_NODISCARD static auto GetPixelClip( const ImDrawData &data, const ImDrawCmd &command, const core::float2 &targetSize ) -> renderer::rhi::Rect;

    private:
        platform::IWindow *mWindow{};
        renderer::rhi::IGpuDevice *mDevice{};

        eastl::unique_ptr<CurveFontLoader> mFonts{};
        eastl::unique_ptr<renderer::FrameGraph> mGraph{};

        renderer::rhi::TextureHandle mTarget{};
        eastl::vector<eastl::unique_ptr<ViewportWindow>> mWindows{};

        // This frame's content.
        eastl::vector<View> mViews{};
        eastl::vector<Image> mImages{};
        eastl::vector<DrawTask> mDrawTasks{};
        eastl::vector<ImDrawVert> mVertices{};
        eastl::vector<core::u32> mIndices{};
        eastl::vector<core::u32> mPageTextures{};

        // ImGui's own textures, by their number.
        ankerl::unordered_dense::map<core::i32, renderer::rhi::TextureHandle> mAtlas{};
        ankerl::unordered_dense::map<const renderer::rhi::ITexture *, TextureUse> mTextureUses{};
        core::u64 mFrame{};
        core::u64 mUploadedFonts{};// the loader's revision in mGlyphBuffer

        renderer::FGBufferHandle mVertexBuffer{};
        renderer::FGBufferHandle mIndexBuffer{};
        renderer::FGBufferHandle mGlyphBuffer{};
        renderer::FGBufferHandle mPageBuffer{};
        renderer::FGPipelineHandle mPipeline{};
        renderer::FGSamplerHandle mLinearSampler{};
        renderer::FGSamplerHandle mPointSampler{};
    };
}// namespace mikoto::imgui

#endif// MIKOTO_IMGUI_IMGUI_RENDERER_HH
