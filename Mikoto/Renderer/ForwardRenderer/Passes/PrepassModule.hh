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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_PREPASS_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_PREPASS_MODULE_HH

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/Rhi/Types.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    inline constexpr core::u32 kMaxActiveLights{ 16'384 };
    inline constexpr core::u32 kMaxLightPerCluster{ 256 };
    /** Matches LightCulling_Comp.slang's group size and small-light-set threshold. */
    inline constexpr core::u32 kLightCullingGroupSize{ 128 };
    /**
     * Dense clusters reuse the light-list storage as one bit per active-light
     * slot. Keep this stride consistent with ClusteringLights_Helpers.slang.
     */
    inline constexpr core::u32 kClusterLightMaskBits{ 32 };
    inline constexpr core::u32 kClusterLightStorageWords{ glm::max( kMaxLightPerCluster, ( kMaxActiveLights + kClusterLightMaskBits - 1 ) / kClusterLightMaskBits ) };

    /** The size of the light grid. */
    struct ClusteredShadingParams {
        core::float4 mGridSize{};
        core::u32 mActiveLightCount{};
    };

    /** A cell of the light grid and the lights that reach it. */
    struct ClusterParameters {
        core::float4 mCenter{};
        core::float4 mClosestPoint{};
        core::float4 mDistanceSquared{};

        core::float4 mMinPoint{};
        core::float4 mMaxPoint{};

        core::u32 mCount{};
        core::u32 mPadding[3]{};
        core::u32 mLightIndices[kClusterLightStorageWords]{};
    };

    /** A light as shaders read it. */
    struct alignas( 16 ) LightParameters {
        core::float4 mPosition{};
        core::float4 mDirection{}; /**< w marks the directional light used as the atmospheric sun. */
        core::float4 mDiffuse{};  /**< Linear color; shaders light with color × mIntensity. */

        core::f32 mCutOff{};
        core::f32 mOuterCutOff{};

        /**
         * Shader units ( GetShaderIntensity, LightUnits.hh ): directional illuminance, point luminous
         * intensity Φ / 4π, spot Φ / Ω over its cone, area luminance, each × kPhotometricScale.
         */
        core::f32 mIntensity{};
        core::f32 mRadius{};

        core::i32 mActiveLightType{};

        core::i32 mShadowIndex{ -1 };
        core::u32 mShadowSlot{};
        core::f32 mPadding{};

        /** Area basis vectors; w stores half width/length and half height, respectively. */
        core::float4 mAreaAxisX{};
        core::float4 mAreaAxisY{};
        // Bindless texture/sampler, manual sRGB decode, source mip count.
        glm::uvec4 mAreaEmission{ 0xffffffffu, 0xffffffffu, 0, 0 };
        core::float4 mAreaEmissionUv{ 1, 1, 0, 0 };
    };

    /** World-space light extraction shared by views of a prepared world revision.
     * Descriptor indices and the selected atmosphere sun are resolved per view.
     */
    struct WorldLightSourceRevision {
        core::u64 mActorID{};
        core::u64 mLightRevision{};
        core::u64 mTransformRevision{};
        core::u32 mType{};
        bool mActive{};

        MKT_NODISCARD auto operator==( const WorldLightSourceRevision & ) const -> bool = default;
    };

    /** A world's lights, ready to upload. */
    struct WorldLightData {
        eastl::vector<WorldLightSourceRevision> mSources{};

        // Lights, the textures they show and their actors.
        eastl::vector<LightParameters> mLights{};
        eastl::vector<rhi::TextureHandle> mEmissionTextures{};
        eastl::vector<core::u32> mActorIDs{};

        /** Lights with a shadow slot, by type: directional, point, spot. Their slots count up from 0. */
        eastl::array<core::u32, 3> mShadowLights{};

        // Revisions it was gathered at.
        core::u64 mPreparedWorldRevision{ ~core::u64{} };
        core::u64 mPreparedGeometryRevision{ ~core::u64{} };
        core::u64 mPreparedSettingsRevision{ ~core::u64{} };
    };

    /** Parameters for the normalized sum of successive Perlin noise octaves. */
    struct FractalBrownianMotionParameters {
        core::u32 mOctaves{ 7 };         /**< Number of noise layers, [1, 12]. */
        core::f32 mPersistence{ 0.5f };  /**< Amplitude multiplier per octave, [0, 1]. */
        core::f32 mLacunarity{ 2.7f };   /**< Frequency multiplier per octave, [1, 4]. */
        core::f32 mBaseFrequency{ 1.0f }; /**< Initial lattice cells across the texture, (0, 64]. */
    };

    /** What the passes before shading made: depth, normals, motion and lights. */
    struct PrepassModuleInfo {
        FGTextureHandle mPerlinNoiseTarget{};
        FGTextureHandle mFractalBrownianMotionTarget{};

        const LightParameters *mCpuLights{};
        core::u32 mShadowRecordCount{};
        // Depth prepass
        FGTextureHandle mDepthPrepassColorTarget{};
        FGTextureHandle mPrepassDepthTarget{};
        GeometryPipelines mDepthPipelines{};

        // GBuffer
        FGTextureHandle mGBufferPositionTarget{};
        FGTextureHandle mGBufferNormalTarget{};
        FGTextureHandle mGBufferContourTarget{}; /**< RGB contour colour; alpha = width / 12. */
        FGTextureHandle mGBufferColorTarget{};
        FGTextureHandle mGBufferEmissiveTarget{};
        GeometryPipelines mGBufferPipelines{};

        /**
         * Visibility buffer (SceneRenderSettings::mVisibilityBufferEnabled). The
         * depth passes ( seed and recovery with occlusion ) also write mVisibilityTarget,
         * ( instance slot, mesh triangle ) per pixel, and the G-buffer guides above are
         * resolved from it in compute, not rasterized.
         */
        bool mVisibilityBufferEnabled{};
        FGTextureHandle mVisibilityTarget{};
        // Opaque instances (no discard) and MASK/BLEND coverage instances.
        GeometryPipelines mVisibilityPipelines{};
        GeometryPipelines mVisibilityCoveragePipelines{};
        FGPipelineHandle mVisibilityResolvePipeline{};

        // Light culling
        core::u32 mClusterCount{};
        FGBufferHandle mClusterBuffer{};

        FGSamplerHandle mAreaEmissionSampler{};
        core::u32 mLightsBufferCount{};
        FGBufferHandle mLightsBuffer{};

        FGPipelineHandle mAabbGenPipeline{};
        FGPipelineHandle mLightCullingPipeline{};

        core::u32 mActiveLightCount{};

        core::float4 mGridSize{};
    };

    /** Draws depth and identifiers before shading, and sorts the lights into a grid. */
    class PrepassModule {
    public:
        explicit PrepassModule( renderer::rhi::RenderResolution resolution );

        auto PrepareWorld() -> void;
        auto SetScene( const scene::World *scene ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;

        auto RegisterAabb( FrameGraph &graph ) -> void;
        auto RegisterGBuffer( FrameGraph &graph ) -> void;
        auto RegisterLightCulling( FrameGraph &graph ) -> void;
        auto SetGBufferGeometryEnabled( bool enabled ) -> void;

        /** Requests the visibility-buffer path for the next registration.
         * @param enabled False keeps DepthPrePass + rasterized GBuffer.
         */
        auto SetVisibilityBufferEnabled( bool enabled ) -> void;

        /** Editor selection/overlays also need depth when lighting is path traced. */
        auto RegisterDepthPrepass( FrameGraph &graph ) -> void;

        /** After GeometryModule::RegisterOcclusionCulling: draws the instances the seed depth
         * missed into the same depth ( and visibility ) target. No-op without occlusion. */
        auto RegisterOcclusionRecovery( FrameGraph &graph ) -> void;

        /**
         * https://rtouti.github.io/graphics/perlin-noise-algorithm
         * Each registers a 1024x1024 fullscreen draw and readback, once per graph.
         * Linear grayscale PNGs are saved in the user's cache ( CacheDirectories::kImagesFolder ).
         */
        auto RegisterPerlinNoise( FrameGraph &graph ) -> void;
        auto RegisterFractalBrownianMotion( FrameGraph &graph ) -> void;

        /** Configure before RegisterFractalBrownianMotion. Registration snapshots these values.
         * Rebuild the graph to generate again; neither generation nor export runs every frame.
         * Throws for values outside the documented ranges.
         */
        auto SetFractalBrownianMotionParameters( const FractalBrownianMotionParameters &parameters ) -> void;

        MKT_NODISCARD auto GetFractalBrownianMotionParameters() const -> FractalBrownianMotionParameters;

    private:
        // [Internal usage]

        // Replaces the rasterized G-buffer pass when the visibility buffer is enabled.
        auto RegisterVisibilityResolve( FrameGraph &graph ) -> void;
        // One depth ( or visibility ) raster of a camera stream.
        auto RegisterDepthStream( FrameGraph &graph, const char *name, GeometryStream stream, bool clear ) -> void;

        auto SetupLightList( TransferContext &ctx, FGBufferHandle lightBuffer, FGSamplerHandle emissionSampler,
            eastl::optional<core::u32> sunLight ) -> void;

    private:
        const scene::World *mScene{};
        const scene::Camera *mCamera{};

        core::u32 mActiveLights{};
        core::u32 mGridSizeX{ 12 };
        core::u32 mGridSizeY{ 12 };
        core::u32 mGridSizeZ{ 24 };
        core::u32 mNumClusters{ mGridSizeX * mGridSizeY * mGridSizeZ };

        bool mGBufferGeometryEnabled{ true };
        bool mVisibilityBufferRequested{};

        eastl::vector<LightParameters> mLights{};

        FractalBrownianMotionParameters mFractalBrownianMotionParameters{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_PREPASS_MODULE_HH
