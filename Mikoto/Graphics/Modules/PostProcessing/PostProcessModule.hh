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

#ifndef MIKOTO_GRAPHICS_POST_PROCESS_MODULE_HH
#define MIKOTO_GRAPHICS_POST_PROCESS_MODULE_HH

#include <glm/glm.hpp>

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/hash_map.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Assets/AssetTexture.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/MeshRenderData.hh>
#include <Graphics/Modules/PostProcessing/EffectSettings.hh>
#include <Graphics/Modules/Surfaces/UserShaderWorld.hh>

#include <Material/PostProcessMaterial.hh>

#include <Math/Math.hh>

#include <Scene/Camera.hh>
#include <Scene/PostProcessVolume.hh>
#include <Scene/World.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    struct RenderGraphKey;
    struct ViewFrame;

    // =================================================
    // Effects of the scene
    // =================================================

    /** One effect of one material, with the values the material has for it. */
    struct ScreenEffect {
        UserShaderHandle mShader{};
        const shaders::ShaderParameterLayout *mLayout{}; /**< of the version that runs */
        UserShaderParameters mValues{};
        const material::PostProcessMaterial *mMaterial{};
        core::f32 mWeight{ 1.0f };
    };

    /** What to tell the person whose values don't fit the effect ( UserCallMemory::Pack ). */
    MKT_NODISCARD auto DescribeEffectProblem( const ScreenEffect &effect, const eastl::string &problem ) -> eastl::string;

    /** Finds the project's screen effects that a view shows. */
    class ScreenEffects final {
    public:
        /** Said once, however often it comes back. */
        auto ReportOnce( const eastl::string &message ) -> void;

        /** Those of a stage: the scene's materials first, then those of the volumes the camera is in, as the engine's own adjustments. */
        MKT_NODISCARD auto Collect( const scene::World *world, const scene::Camera *camera, material::PostProcessStage stage ) -> eastl::vector<ScreenEffect>;

        /** Whether a world has any, seen or not. */
        MKT_NODISCARD static auto HasAny( const scene::World &world ) -> bool;

    private:
        // [Internal usage]
        auto Add( const material::PostProcessMaterial &material, core::f32 weight, eastl::vector<ScreenEffect> &effects ) -> void;
        MKT_NODISCARD auto LoadTexture( const filesystem::Path &path ) -> rhi::TextureHandle;

    private:
        eastl::vector<eastl::string> mReported{};
        eastl::hash_map<eastl::string, asset::AssetHandle<asset::Texture>> mTextures{};// by file
    };

    // =================================================
    // Bloom of the scene
    // =================================================

    /**
     * The bloom of the scene's post-process materials, blended by the volumes the camera is in.
     * @param fallback The project's, which fills what volumes leave open.
     * @param volumes Kept by the caller, so that it isn't allocated in every frame.
     * @return Nothing when no material has one: the project's applies.
     */
    MKT_NODISCARD auto GetViewBloom( const scene::World *scene, const scene::Camera *camera, const BloomSettings &fallback,
        eastl::vector<scene::PostProcessVolumeContribution> &volumes ) -> eastl::optional<BloomSettings>;

    // =================================================
    // The module
    // =================================================

    /** CORTAO ( base/Cortao_Helpers.slang ): packed depth and normal mips, workgroup sizes. */
    inline constexpr core::u32 kCortaoMipCount{ 6 };
    inline constexpr core::u32 kCortaoMaxMips{ 8 };
    inline constexpr core::u32 kCortaoGroupSize{ 8 };
    inline constexpr core::u32 kCortaoMainGroupSize{ 16 };

    /** SSAO compute passes; matches kSsaoGroupSize in base/SSAO_Helpers.slang. */
    inline constexpr core::u32 kSsaoGroupSize{ 8 };

    /**
     * Set on a shading pass's AO texture index when the texture carries bent normals; matches
     * kAoBentNormalBit in PBR_Shading_Frag.slang.
     */
    inline constexpr core::u32 kAoBentNormalBit{ 1u << 30 };

    /**
     * Match GTAO_Helpers.slang. Separate textures expose each reduction to the
     * graph until texture-subresource views are part of its public API.
     */
    inline constexpr core::u32 kGtaoDepthLevelCount{ 5 };
    inline constexpr core::u32 kGtaoGroupSize{ 8 };

    inline constexpr core::u32 kMaxBloomChainImages{ 7 };
    /** Structured-buffer ABI mirrored by PostProcessMaterial_Frag.slang. */
    struct PostProcessMaterialData {
        core::float4 mTintColor{ 1.0f };
        core::f32 mContrast{ 1.0f };
        core::f32 mSaturation{ 1.0f };

        core::u32 mStage{};
        core::u32 mPadding{};

        material::ColorGradientSettings mGradient{};

        // Colour correction.
        core::float4 mWhiteBalance{};
        core::float4 mRed{ 1.0f, 0.0f, 0.0f, 0.0f };
        core::float4 mGreen{ 0.0f, 1.0f, 0.0f, 0.0f };
        core::float4 mBlue{ 0.0f, 0.0f, 1.0f, 0.0f };

        // Colour grading.
        core::float4 mSlope{ 1.0f };
        core::float4 mOffset{};
        core::float4 mPower{ 1.0f };
        core::float4 mShadows{ 1.0f };
        core::float4 mMidtones{ 1.0f };
        core::float4 mHighlights{ 1.0f };
        core::float4 mRanges{ 0.0f, 0.333f, 0.55f, 1.0f };
        core::float4 mGradingControls{ 1.0f, 1.0f, 1.0f, 0.0f };

        // Film grain.
        core::float4 mGrainShape{};
        core::float4 mGrainSampling{};

        LensDistortionParameters mLens{};

        core::float4 mBlend{ 1.0f, 0.0f, 0.0f, 0.0f }; /**< weight, volume flag. */
        material::MaterialGraphBinding mGraph{};
    };

    /** Resources of the post-process materials that run at one point of the frame. */
    struct PostProcessMaterialStageInfo {
        FGBufferHandle mMaterials{};
        FGTextureHandle mColorImage{};
        FGSamplerHandle mSampler{};
        FGPipelineHandle mPipeline{};
        core::u32 mMaterialCount{};
        core::float2 mChromaticAberration{};// x the fringe's width ( percent ), y its start offset
        /** This cache belongs to the graph buffer and starts empty after rebuilds. */
        eastl::vector<PostProcessMaterialData> mUploadedMaterials{};
        MaterialGraphPayload mGraphPayload{};
    };

    /** What post-processing reads and writes in the graph. */
    struct PostProcessModuleInfo {
        /**
         * Published by either CORTAO or GTAO; lighting and diagnostic consumers
         * depend on this handle rather than an algorithm-specific blur target.
         */
        FGTextureHandle mScreenSpaceAoTarget{};
        bool mScreenSpaceAoHasBentNormals{}; /**< CORTAO: yzw hold the world-space bent normal. */

        FGBufferHandle mExposureHistogram{};
        FGBufferHandle mExposureHistory{};
        FGBufferHandle mExposureReadback{};
        scene::ExposureSettings mExposureSettings{};
        eastl::optional<core::f32> mMeteredEv{}; /**< A few frames old; empty unless the view is automatic. */
        eastl::optional<core::f32> mMeteredExposure{}; /**< What the picture was multiplied by then. */
        core::f32 mExposureDeltaTime{};
        bool mResetExposure{ true };

        /** CORTAO: occluder and bent-normal lookup tables, uploaded once per graph. */
        FGTextureHandle mCortaoOccluderTable{};
        FGBufferHandle mCortaoBentNormalTable{};
        // GTAO
        eastl::array<FGTextureHandle, kGtaoDepthLevelCount> mGtaoDepthLevels{};
        FGTextureHandle mGtaoRawVisibility{};
        FGTextureHandle mGtaoEdges{};

        // Bloom
        BloomSettings mBloomSettings{};
        FGTextureHandle mBloomSource{}; /**< what the chain starts from: the scene or a material's output */
        FGSamplerHandle mBloomSampler{};
        FGTextureHandle mBloomResult{};

        FGPipelineHandle mBloomUpSamplePipeline{};
        FGPipelineHandle mBloomDownSamplePipeline{};

        // Starts at half resolution. Keep each downsample for reconstruction;
        // upsampling writes separate images, never sampling its own attachment.
        /** A picture and its size. */
        struct ImageDescription {
            core::u32 mWidth{};
            core::u32 mHeight{};
            FGTextureHandle mImage{};
            FGTextureHandle mReconstructed{};
        };
        eastl::fixed_vector<ImageDescription, kMaxBloomChainImages> mBloomChainImages{};

        // Post-process
        PostProcessMaterialStageInfo mBeforeToneMapping{};
        PostProcessMaterialStageInfo mAfterToneMapping{};

        /** Infinite grid */
        FGPipelineHandle mInfiniteGridPipeline{};
    };

    /** Bloom, exposure and post-process materials. */
    class PostEffectsPass {
    public:
        /** What the frame graph calls its passes, by what they do. */
        static constexpr core::cstr kPassGroup{ "Post processing" };
        static constexpr core::cstr kOcclusionPassGroup{ "Ambient occlusion" };
        static constexpr core::cstr kDebugPassGroup{ "Debug views" };

        /** Maximum material applications per stage, matching the upload buffer. */
        static constexpr core::u32 kMaxPostProcessMaterials{ 4096 };

        explicit PostEffectsPass( rhi::RenderResolution resolution );

        auto Prepare( const ViewFrame &frame, core::Blackboard &blackboard ) -> void;

        auto SetPreviewMaterial( const material::PostProcessMaterial& material ) -> void;

        /**
         * Spreads light around bright things ( BloomSettings ).
         * @param picture The finished picture before tone mapping.
         * @param emission What materials with bloom emit, for the project's glow. Without it, glow starts from the picture.
         */
        auto RegisterBloom( FrameGraph &graph, FGTextureHandle picture, FGTextureHandle emission = {} ) -> void;

        /** GPU histogram and per-view adaptation history. Register after the HDR
         * material stage and before tone mapping; image-only previews may omit it.
         * hdrSource must already exist and contain scene HDR before creative grading.
         * Ordinary camera motion preserves history. Camera resets, projection/
         * source-camera changes and scene/graph replacement reinitialize it.
         */
        auto RegisterEyeAdaptationPass( FrameGraph &graph, FGTextureHandle hdrSource ) -> void;

        /** Registers a material filter/upload pass and a full-screen draw pass.
         * @param graph Graph receiving the stage's material buffer and output texture.
         * @param stage Selects HDR input before tone mapping or display color after it.
         * @param source Optional input override in the stage's color space (HDR before tone mapping).
         * Register after the stage's source image has been created. Every active
         * scene component applies in stable entity-ID order. Volume coverage blends
         * priority-ordered grades of the ungraded input over that scene stack, so a
         * referenced scene material remains global without applying twice inside.
         * Lens/chromatic resampling occurs once per stage; volume coverage overrides
         * the first enabled scene lens/chromatic settings, including disabled effects.
         * Register the after stage after camera effects so grain retains its pixel detail.
         */
        auto RegisterPostProcess( FrameGraph& graph,
            material::PostProcessStage stage = material::PostProcessStage::eBeforeToneMapping,
            FGTextureHandle source = {} ) -> void;

        /** Editor overlay in display color space; register after tone mapping. */
        auto RegisterInfiniteGrid( FrameGraph& graph ) -> void;

        /** The exposure an automatic view was last given. Passes before the metering read the last frame's. */
        auto RegisterExposureHistory( FrameGraph &graph ) -> void;

        /** This frame's settings, right before the graph executes: it asks by them which passes have work. */
        auto Prepare( core::Blackboard &blackboard ) -> void;

        auto SetEnableBloom( bool value ) -> void;

        /** What stays for the graph's life; before the passes are registered. */
        auto Configure( const RenderGraphKey &key, const AmbientOcclusionSettings &occlusion ) -> void;

        /** CORTAO ( Isheden, Carbon Engine implementation, MIT ): prepass, main pass and filter. */
        auto RegisterCortao( FrameGraph& graph ) -> void;

        /** Hemisphere-kernel SSAO: occlusion pass, then a depth-aware blur. */
        auto RegisterSsao( FrameGraph& graph ) -> void;
        auto RegisterGtao( FrameGraph &graph ) -> void;

        /** Checks whether active post-process graphs consume geometric normals.
         * @param world World whose post-process components and volumes are queried.
         * @return True when a graph needs the view's normal buffer.
         */
        MKT_NODISCARD auto GetSceneNormalsRequired( const scene::World* world ) const -> bool;

    private:
        /** Which of the patterns of ambient occlusion a frame takes: always the first when nothing averages them. */
        MKT_NODISCARD auto GetNoiseFrame() const -> core::u32;

        // [Internal usage]
        auto PrepareBloom( PostProcessModuleInfo &post ) -> void;
        auto PrepareExposure( PostProcessModuleInfo &post ) -> void;
        auto UpdateGraphInputs( material::PostProcessStage stage ) -> void;
        auto SetupPostProcessMaterials( TransferContext& ctx, core::Blackboard& b, material::PostProcessStage stage ) -> void;

    private:
        bool mAdaptsExposure{}; /**< The graph has the passes for it. */
        bool mResetExposure{ true };
        bool mExposureWasActive{};
        core::f64 mLastExposureTime{};
        core::u64 mExposureRevision{};
        core::float4x4 mExposureProjection{};

        const scene::World* mScene{};
        const scene::Camera* mCamera{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        // Materials of this view, and the volumes they come from.
        eastl::vector<PostProcessMaterialData> mPostProcessMaterials{};
        eastl::vector<scene::PostProcessVolumeContribution> mVolumeContributions{};

        // Material Editor preview.
        eastl::optional<PostProcessMaterialData> mPreviewMaterial{};
        material::MaterialGraphProgram mPreviewGraph{};

        eastl::array<bool, 2> mNeedsSceneNormals{};
        core::float2 mPreviewChromaticAberration{};

        // Editor grid appearance; changes update push constants without rebuilding pipelines.
        InfiniteGridSettings mInfiniteGrid{};
        InfiniteGridPlane mInfiniteGridPlane{ InfiniteGridPlane::eGround };

        // Bloom
        BloomSettings mBloomSettings{};
        FGTextureHandle mBloomPicture{};
        FGTextureHandle mBloomEmission{};
        core::f32 mExposure{ 1.0f };

        // GTAO parameters update pass constants; denoise-pass count is captured
        // when the renderer rebuilds the graph, just like the AO method itself.
        GtaoSettings mGtaoSettings{};

        CortaoSettings mCortaoSettings{};
        core::u64 mFrameIndex{};
        bool mIsAveraged{};
        SsaoSettings mSsaoSettings{};
        eastl::vector<core::ubyte> mCortaoOccluderData{};
        eastl::vector<core::ubyte> mCortaoBentNormalData{};
        bool mCortaoTablesUploaded{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_POST_PROCESS_MODULE_HH
