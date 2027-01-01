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

#ifndef MIKOTO_GRAPHICS_THUMBNAIL_RENDERER_HH
#define MIKOTO_GRAPHICS_THUMBNAIL_RENDERER_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>

#include <Assets/AssetAnimation.hh>
#include <Assets/AssetModel.hh>
#include <Assets/Impostor.hh>
#include <Assets/TextureUploader.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>
#include <FrameGraph/ShaderLibrary.hh>

#include <Graphics/Core/MeshRenderData.hh>
#include <Graphics/Core/Renderer.hh>
#include <Graphics/Modules/PostProcessing/PostProcessModule.hh>
#include <Graphics/Modules/Surfaces/SurfaceModule.hh>

#include <Rhi/GpuDevice.hh>
#include <Rhi/Types.hh>

#include <Scene/World.hh>

namespace mikoto::graphics {

    // =================================================
    // Passes
    // =================================================

    /** Keep preview grounds and subjects above the editor grid's Y=0 plane. */
    inline constexpr core::f32 kPreviewStageElevation{ 0.2f };

    /** The camera and the lighting of a preview. */
    struct ThumbnailPreviewSettings {
        core::f32 mYaw{ 35.0f };
        core::f32 mPitch{ 18.0f };
        core::f32 mDistance{ 4.5f };

        // Browser thumbnails fit the model;
        // interactive previews retain manual zoom.
        bool mFrameModelBounds{};
        bool mFitMaterialSphere{};
        core::f32 mExposure{ 1.0f };
        core::f32 mEnvironmentIntensity{ 1.0f };

        /** Perceptual roughness of the prefiltered background (0 = sharp, 1 = diffuse). */
        core::f32 mBackgroundBlur{ 0.0f };

        // The key light.
        core::f32 mLightYaw{ -35.0f };
        core::f32 mLightElevation{ 55.0f };
        core::f32 mLightIntensity{ 3.0f }; /**< In shader units ( LightUnits.hh ): 3 is a 30,000 lx sun. */

        bool mGround{ true };
        bool mInfiniteGrid{}; /**< Interactive previews opt in; browser tiles stay uncluttered. */
        bool mShadows{ true };

        rhi::TextureHandle mEnvironment{};
        BloomSettings mBloom{ BloomLook{ .mMethod = BloomMethod::eGlow } };

        core::Ref<asset::Animation> mAnimation{};
        core::f32 mAnimationRatio{ 0.35f };
    };

    /**
     * A compact preview scene: no editor entities, physics world, selection,
     * clustered-light buffers, or full-scene geometry arena. All preview graph
     * resources and passes are declared here and in ThumbnailPasses.cc.
     */
    class ThumbnailPasses final {
    public:
        ThumbnailPasses( asset::ModelHandle model, core::u32 width, core::u32 height,
            core::Ref<asset::Animation> animation = {}, core::f32 animationRatio = 0.35f );

        auto RegisterBloom( FrameGraph& graph ) -> void;
        auto RegisterUpload( FrameGraph& graph ) -> void;
        auto RegisterShadows( FrameGraph& graph ) -> void;
        auto RegisterTonemap( FrameGraph& graph ) -> void;
        auto RegisterReadback( FrameGraph& graph ) -> void;
        auto RegisterPrefilter( FrameGraph& graph ) -> void;
        auto RegisterMaterials( FrameGraph& graph ) -> void;
        auto RegisterAudioFrame( FrameGraph& graph ) -> void;
        auto RegisterEnvironment( FrameGraph& graph ) -> void;
        auto RegisterSampledOutput( FrameGraph& graph ) -> void;

        /** Other materials for the model's meshes, by MeshNode::GetMeshIndex. Before anything is registered. */
        auto SetMaterials( eastl::span<const core::Ref<material::SurfaceMaterial>> materials ) -> void;

        /** Photographs the model from all around instead, without light. Needs RegisterUpload alone. */
        auto RegisterImpostor( FrameGraph& graph, const asset::ImpostorDescription& description ) -> void;
        MKT_NODISCARD auto ReadImpostor( const FGResources& resources ) const -> asset::ImpostorPictures;

        auto GetOutput() const -> FGTextureHandle;
        auto ReadImage( const FGResources& resources ) const -> asset::ImageHandle;
        auto Prepare( const ThumbnailPreviewSettings& settings, material::MaterialHandle material, bool readback ) -> void;

    private:
        // [Internal types]

        // Match ForwardRenderer: 512 cubemap, complete roughness mip chain.
        static constexpr core::u32 kPrefilterSize{ 512 };
        static constexpr core::u32 kPrefilterMipCount{ 10 };

        // How ThumbnailMaterial_Frag.slang shades a draw ( DrawData::mPreview ).
        enum class PreviewKind : core::u32 {
            eSurface,        // the draw's OpenPBR material
            eGround,         // the stage under the model
            eEquirectangular,// a skybox material's lat-long image
            eCubeFaces,      // a skybox material's six faces
            ePostProcess,    // a post-process material's tint, contrast and saturation
        };

        struct Mesh {
            const asset::MeshNode* mMesh{};
            FGBufferHandle mVertices{};
            FGBufferHandle mIndices{};

            core::Ref<material::SurfaceMaterial> mMaterial{};

            core::usize mPaletteOffset{};
            core::u32 mJointCount{};

            core::float3 mCenter{};
        };
        struct Parameters {
            // Buffer addresses.
            core::u64 mScene{};
            core::u64 mDraws{};

            core::u32 mDrawIndex{};
            core::u32 mSampler{};

            // Bindless descriptors.
            core::u32 mShadow{};
            core::i32 mEnvironment{ -1 };
            core::u32 mMode{};
            core::u32 mColor{};
            core::u32 mClampSampler{};

            core::u32 mBloom{};
            core::u32 mPrefilter{};
            core::u32 mPrefilterMipCount{};
            // OpenPbrTableBindings ( openpbr/OpenPbr_Tables.slang ): each table's SRV, then the sampler.
            eastl::array<core::u32, material::kOpenPbrTableCount> mOpenPbrTables{};
            core::u32 mOpenPbrSampler{};
        };

        /** The pictures of an impostor while they are drawn. */
        struct ImpostorTargets {
            asset::ImpostorDescription mDescription{};
            FGBufferHandle mFrame{};
            FGTextureHandle mColor{};
            FGTextureHandle mSurface{};
            FGTextureHandle mDepth{};
            FGBufferHandle mColorReadback{};
            FGBufferHandle mSurfaceReadback{};
            FGPipelineHandle mPipeline{};
        };

        // Mirrors ImpostorBakeFrame in base/ImpostorBake_Helpers.slang.
        struct ImpostorBakeFrame {
            core::float4 mSphere{};
            core::u32 mGrid{};
            core::u32 mUpperHalfOnly{};
            core::uint2 mPadding{};
        };

    private:
        // [Internal usage]
        MKT_NODISCARD auto GetImpostorSide() const -> core::u32;
        auto DrawImpostor( RasterContext& context ) -> void;
        auto Upload( TransferContext& context ) -> void;
        auto DeclareGeometryReads( FGTask& task ) const -> void;
        auto DrawMeshes( RasterContext& context, bool shadow ) -> void;
        auto ParametersFor( RasterContext& context, core::u32 mode ) const -> Parameters;
        auto SetViewport( RasterContext& context, core::u32 width, core::u32 height ) const -> void;

    private:
        struct alignas( 16 ) SceneData {
            // Views.
            core::float4x4 mViewProjection{ 1.0f };
            core::float4x4 mInverseViewProjection{ 1.0f };
            core::float4x4 mLightViewProjection{ 1.0f };
            core::float4 mCamera{};

            core::float4 mLightDirection{};
            core::float4 mLightColor{};

            core::float4 mSettings{};
            core::float4 mBloom{};
            core::float4 mPreviewOptions{};
        };

        struct alignas( 16 ) DrawData {
            core::float4x4 mModel{ 1.0f };
            core::float4x4 mNormal{ 1.0f };

            // Buffer addresses.
            core::u64 mVertices{};
            core::u64 mIndices{};
            core::u64 mPalette{};

            core::u32 mJointCount{};
            PreviewKind mPreview{ PreviewKind::eSurface };
            // A skybox preview's faces ( +X, -X, +Y, -Y, +Z, -Z, or the lat-long image first ), and the
            // faces stored as 8-bit UNORM, whose colour is gamma-encoded.
            eastl::array<core::i32, 6> mSkyFaces{ -1, -1, -1, -1, -1, -1 };
            core::u32 mSkyUnormFaces{};
            core::u32 mMirrored{};// The instance reflects, so front faces wind the other way.
            // Skybox: ambient scale. Post process: tint ( RGB, its strength in W ), then contrast and saturation.
            core::float4 mPreviewTint{};
            core::float4 mPreviewFactors{};
            MeshMaterialInfo mMaterial{};
        };

        core::u32 mWidth{};
        core::u32 mHeight{};
        asset::ModelHandle mModel{};

        core::float4x4 mNormalization{ 1.0f };
        core::float3 mNormalizedHalfExtent{};
        core::float4 mSphere{}; // around the model, in its own space
        ImpostorTargets mImpostor{};

        ThumbnailPreviewSettings mSettings{};
        material::MaterialHandle mOverride{};

        SceneData mSceneData{};

        eastl::vector<Mesh> mMeshes{};
        eastl::vector<DrawData> mDrawData{};
        MaterialGraphPayload mGraphPayload{};
        eastl::vector<core::float4x4> mPalettes{};

        bool mReadback{};

        FGBufferHandle mSceneBuffer{};
        FGBufferHandle mDrawBuffer{};
        FGBufferHandle mReadbackBuffer{};
        FGBufferHandle mPaletteBuffer{};

        FGTextureHandle mShadow{};

        // Lookup tables of the material model.
        OpenPbrTablesModule mOpenPbrTablesModule{};
        OpenPbrTablesInfo mOpenPbrTables{};

        // Images.
        FGTextureHandle mDepth{};
        FGTextureHandle mHdr{};
        FGTextureHandle mOutput{};
        FGTextureHandle mBloomSeed{};

        FGTextureHandle mPrefilter{};
        FGPipelineHandle mPrefilterPipeline{};

        // Bloom chain.
        eastl::array<FGTextureHandle, 5> mBloomDown{};
        eastl::array<FGTextureHandle, 4> mBloomUp{};

        FGSamplerHandle mSampler{};
        FGSamplerHandle mClampSampler{};

        FGPipelineHandle mShadowPipeline{};
        FGPipelineHandle mOpaquePipeline{};
        FGPipelineHandle mTransparentPipeline{};
        FGPipelineHandle mEnvironmentPipeline{};
        FGPipelineHandle mTonemapPipeline{};
        FGPipelineHandle mBloomPipeline{};
    };

    // =================================================
    // The renderer
    // =================================================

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
    class ThumbnailRenderer final : public IRenderer {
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
            const ThumbnailPreviewSettings& settings,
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
        auto SubmitPreview( const ThumbnailPreviewSettings& settings, material::MaterialHandle material ) -> void;

    private:
        rhi::IGpuDevice* mDevice{};
        core::u32 mGpuView{};
        ShaderLibrary* mShaderLibrary{};

        eastl::string mError{};
        eastl::string mShaderPath{};

        eastl::unique_ptr<FrameGraph> mGraph{};
        eastl::unique_ptr<ThumbnailPasses> mPasses{};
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

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_THUMBNAIL_RENDERER_HH
