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

#ifndef MIKOTO_RENDERER_PASSES_THUMBNAIL_PASSES_HH
#define MIKOTO_RENDERER_PASSES_THUMBNAIL_PASSES_HH

#include <EASTL/span.h>
#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/AssetModel.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Assets/AssetAnimation.hh>

#include <Renderer/Core/MeshMaterialInfo.hh>
#include <Renderer/ForwardRenderer/Passes/OpenPbrTablesModule.hh>
#include <Assets/Impostor.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>

#include <Renderer/Core/MaterialGraphPayload.hh>

namespace mikoto::renderer {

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
        MKT_NODISCARD auto ReadImpostor( const FGResourceManager& resources ) const -> asset::ImpostorPictures;

        auto GetOutput() const -> FGTextureHandle;
        auto ReadImage( const FGResourceManager& resources ) const -> asset::ImageHandle;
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
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_PASSES_THUMBNAIL_PASSES_HH

