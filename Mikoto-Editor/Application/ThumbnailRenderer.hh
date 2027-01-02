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

#ifndef MIKOTO_APPLICATION_THUMBNAIL_RENDERER_HH
#define MIKOTO_APPLICATION_THUMBNAIL_RENDERER_HH

#include <EASTL/functional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>

#include <Assets/AssetAnimation.hh>
#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/FrameGraph.hh>
#include <FrameGraph/ShaderLibrary.hh>

#include <Graphics/Core/Renderer.hh>
#include <Graphics/Core/ThumbnailPasses.hh>

#include <Rhi/GpuDevice.hh>
#include <Rhi/Types.hh>

namespace mikoto::editor {

    /** How the thumbnail renderer starts. */
    struct ThumbnailRendererCreateInfo {
        rhi::IGpuDevice* mDevice{};
        eastl::string_view mName{};
        eastl::string_view mShaderBasePath{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        auto SetName( eastl::string_view name ) -> ThumbnailRendererCreateInfo&;
        auto SetDevice( rhi::IGpuDevice* device ) -> ThumbnailRendererCreateInfo&;
        auto SetShaderBasePath( eastl::string_view path ) -> ThumbnailRendererCreateInfo&;
        auto SetRenderResolution( rhi::RenderResolution resolution ) -> ThumbnailRendererCreateInfo&;
    };

    /** Draws small pictures of models and materials for the Content Browser and for previews. */
    class ThumbnailRenderer final : public graphics::IRenderer {
    public:
        // Render-thread API. One job is retained until its submission completes;
        // Preparing a model and compiling shaders happen on other threads; Poll never waits. The callback receives owned RGBA
        // pixels for caching.
        // A supplied image bypasses model rendering and is uploaded directly.
        using PreviewCallback = eastl::function<void( asset::ImageHandle )>;

        explicit ThumbnailRenderer( const ThumbnailRendererCreateInfo& spec );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        auto BeginModelPreview( asset::ModelHandle model,
            const graphics::ThumbnailPreviewSettings& settings,
            material::MaterialHandle material = {},
            PreviewCallback callback = {},
            core::u32 width = 512, core::u32 height = 512, asset::ImageHandle image = {} ) -> bool;

        /** Apply the scene post-process passes to a scene-linear HDR reference image. */
        auto BeginPostProcessPreview( const rhi::TextureHandle& source, const material::PostProcessMaterial& material ) -> bool;

        auto Poll() -> void;

        MKT_NODISCARD auto IsBusy() const -> bool;
        MKT_NODISCARD auto GetPreviewError() const -> eastl::string_view;
        MKT_NODISCARD auto GetPreviewTexture() const -> rhi::TextureHandle;

        MKT_NODISCARD auto UploadPreview( asset::ImageHandle image ) -> rhi::TextureHandle;

        /**
         * It creates the reduced version, there is no need
         * to render the full texture when displayed icon will be very small
         */
        MKT_NODISCARD auto GenerateThumbnail( asset::ModelHandle model, core::i32 width, core::i32 height ) -> rhi::TextureHandle;

        MKT_NODISCARD static auto RenderTexturePreview( const asset::ImageHandle& source, core::u32 width, core::u32 height ) -> asset::ImageHandle;

        /**
         * Decodes audio into separate white waveform bars on an opaque black background.
         * @param path Encoded audio file supported by the audio module's decoder.
         * @param width Preview width in pixels, from 1 through 4096.
         * @param height Preview height in pixels, from 1 through 4096.
         * @returns Owned RGBA8 pixels showing the complete clip's peak-normalized waveform.
         * @throws core::RuntimeException If audio decoding is unavailable or fails, or dimensions are invalid.
         * CPU-only and worker-safe. Channels contribute separate extrema so opposite-phase
         * stereo cannot cancel. Decoding uses bounded chunks rather than retaining the whole PCM clip.
         */
        MKT_NODISCARD static auto RenderAudioPreview( const filesystem::Path& path, core::u32 width = 512, core::u32 height = 512 ) -> asset::ImageHandle;

        MKT_NODISCARD static auto Create( const ThumbnailRendererCreateInfo& spec ) -> eastl::unique_ptr<ThumbnailRenderer>;

        ~ThumbnailRenderer() override;

    private:
        // [Internal types]
        struct Preparation;
        struct GraphBuild;
        struct PostProcessPreview;

    private:
        // [Internal usage]
        MKT_NODISCARD auto CreateTexture( const asset::Image &image, eastl::string_view name ) -> rhi::TextureHandle;
        auto StartGraphBuild( Preparation& preparation ) -> void;
        auto FinishGraphBuild() -> void;
        auto Fail( eastl::string_view error ) -> void;
        auto SubmitPreview( const graphics::ThumbnailPreviewSettings& settings, material::MaterialHandle material ) -> void;

    private:
        rhi::IGpuDevice* mDevice{};
        core::u32 mGpuView{};
        graphics::ShaderLibrary* mShaderLibrary{};

        eastl::string mError{};
        eastl::string mShaderPath{};

        eastl::unique_ptr<graphics::FrameGraph> mGraph{};
        eastl::unique_ptr<graphics::ThumbnailPasses> mPasses{};
        eastl::shared_ptr<Preparation> mPreparation{};
        eastl::unique_ptr<GraphBuild> mBuild{};
        eastl::unique_ptr<PostProcessPreview> mPostProcessPreview{};
        eastl::unique_ptr<PostProcessPreview> mPostProcessBuild{}; // Until its shaders are ready.

        asset::ModelHandle mPreviewModel{};
        core::Ref<asset::Animation> mPreviewAnimation{};
        core::f32 mPreviewAnimationRatio{};
        asset::ImageHandle mCompletedImage{};

        core::u32 mWidth{};
        core::u32 mHeight{};
        PreviewCallback mCallback{};
        rhi::TextureHandle mFlatPreview{};
        eastl::unique_ptr<asset::TextureUploader> mUploads{};

        bool mBusy{};
        bool mCompleted{};
        bool mShowPostProcessPreview{};

    };

}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_THUMBNAIL_RENDERER_HH
