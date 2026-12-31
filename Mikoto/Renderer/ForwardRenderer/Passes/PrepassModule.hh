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

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/IesProfile.hh>
#include <Renderer/ForwardRenderer/Passes/ClusterLists.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/Rhi/Types.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    inline constexpr core::u32 kMaxActiveLights{ 16'384 };

    /** Different IES profiles that lights can have at once: the slices of PrepassModuleInfo::mLightProfiles. */
    inline constexpr core::u32 kMaxLightProfiles{ 64 };

    /**
     * The view's light grid as shaders find it, through CameraData::mLights ( base/SceneLights.slang ).
     * The light list starts with the suns, then every other light that reaches into the view, then
     * those that only a wider capture of the view can see.
     */
    struct LightGridFrame {
        core::u64 mLists{};       /**< ClusterLists::GetLists */
        core::u64 mIndices{};     /**< ClusterLists::GetIndices */
        core::u64 mReaches{};     /**< LightReach per light */
        core::u64 mDetails{};     /**< LightDetails per light */
        core::uint4 mGrid{};      /**< clusters across, down and in depth, and all of them */
        core::u32 mSunCount{};    /**< no cluster lists them: they reach everywhere */
        core::u32 mViewCount{};   /**< suns and lights in the view */
        core::u32 mLightCount{};  /**< all of them */
        core::u32 mCapacity{};    /**< entries mIndices has room for */
    };

    /** A light of the scene. Shaders read it in two parts, LightReach and LightDetails. */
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

        /** The light's shadow record, or -1. A world's lamps that cast shadows have kMaxShadowSuns, until a view has ranked them. */
        core::i32 mShadowIndex{ -1 };
        core::u32 mShadowSlot{}; /**< suns: which one it is of those that cast shadows */
        core::f32 mPadding{};

        /** Area basis vectors; w stores half width/length and half height, respectively. */
        core::float4 mAreaAxisX{};
        core::float4 mAreaAxisY{};
        // Bindless texture/sampler, manual sRGB decode, source mip count. With an IES profile the last two
        // are kLightProfileIes and its slice.
        glm::uvec4 mAreaEmission{ 0xffffffffu, 0xffffffffu, 0, 0 };
        core::float4 mAreaEmissionUv{ 1, 1, 0, 0 };
    };

    /** What decides whether a light reaches a point: read for every light of a cluster ( base/LightInfo.slang ). */
    struct alignas( 16 ) LightReach {
        core::float4 mPosition{};
        core::float4 mDirection{};

        core::f32 mCutOff{};
        core::f32 mOuterCutOff{};
        core::f32 mRadius{};
        core::i32 mActiveLightType{};
    };

    /** The rest of a light: read for those that do. */
    struct alignas( 16 ) LightDetails {
        core::float4 mDiffuse{};
        core::float4 mAreaAxisX{};
        core::float4 mAreaAxisY{};
        glm::uvec4 mAreaEmission{};
        core::float4 mAreaEmissionUv{};

        core::f32 mIntensity{};
        core::i32 mShadowIndex{};
        core::u32 mShadowSlot{};
        core::f32 mPadding{};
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

        // Lights, the textures they show, the profiles that shape them and their actors.
        eastl::vector<LightParameters> mLights{};
        eastl::vector<rhi::TextureHandle> mEmissionTextures{};
        eastl::vector<eastl::shared_ptr<const IesProfile>> mProfiles{};
        eastl::vector<core::u32> mActorIDs{};
        eastl::vector<core::u32> mBodyIDs{}; /**< the actor that looks like the light, which casts no shadow in it */

        /** Lights that cast shadows, by type: directional, point, spot, area. The suns' slots count up from 0. */
        eastl::array<core::u32, 4> mShadowLights{};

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

    /** Meters from its position that a light reaches, its own shape included. */
    MKT_NODISCARD auto GetLightReach( const LightParameters &light ) -> core::f32;
    /** How much of the picture's height that takes, up to all of it for a camera inside. */
    MKT_NODISCARD auto GetLightScreenShare( const LightParameters &light, const scene::Camera &camera ) -> core::f32;

    /** What the passes before shading made: depth, normals, motion and lights. */
    struct PrepassModuleInfo {
        FGTextureHandle mPerlinNoiseTarget{};
        FGTextureHandle mFractalBrownianMotionTarget{};

        const LightParameters *mCpuLights{};
        const core::u32 *mCpuLightObjects{}; /**< the actor of each */
        const core::u32 *mCpuLightBodies{};  /**< WorldLightData::mBodyIDs */
        core::u32 mShadowRecordCount{};
        // Depth prepass
        FGTextureHandle mDepthPrepassColorTarget{}; /**< the depth view; none where it is only for debugging and nobody asked for that */
        FGTextureHandle mPrepassDepthTarget{};
        GeometryPipelines mDepthPipelines{};

        // GBuffer
        // What each pixel's mesh leaves for later passes ( base/SurfaceGuides.slang ).
        FGTextureHandle mGBufferDistanceTarget{}; /**< meters along the view axis; 0 without a mesh */
        FGTextureHandle mGBufferNormalTarget{};   /**< in the world, octahedral; alpha 0 without a mesh */
        FGTextureHandle mGBufferContourTarget{}; /**< RGB contour colour; alpha = width / 12. */
        FGTextureHandle mGBufferColorTarget{};
        FGTextureHandle mGBufferEmissiveTarget{};
        GeometryPipelines mGBufferPipelines{};

        /**
         * Whether the depth passes ( seed and recovery with occlusion ) also write mVisibilityTarget,
         * ( instance slot, mesh triangle ) per pixel. SurfaceModule then fills the guides above from
         * it; without it, in path tracing, they are drawn.
         */
        bool mVisibilityBufferEnabled{};
        FGTextureHandle mVisibilityTarget{};
        // Opaque instances (no discard) and MASK/BLEND coverage instances.
        GeometryPipelines mVisibilityPipelines{};
        GeometryPipelines mVisibilityCoveragePipelines{};
        // The same for clusters, opaque and mask.
        eastl::array<FGPipelineHandle, 2> mClusterPipelines{};
        // Small clusters are drawn by a compute shader into a picture of their own, then merged.
        FGBufferHandle mSmallClusterTarget{};
        FGPipelineHandle mSmallClusterClearPipeline{};
        FGPipelineHandle mSmallClusterPipeline{};
        FGPipelineHandle mSmallClusterMergePipeline{};

        // Light culling
        core::uint4 mClusterGrid{};      /**< clusters across, down and in depth, and all of them */
        FGBufferHandle mClusterBounds{}; /**< a box in view space per cluster */

        FGSamplerHandle mAreaEmissionSampler{};
        FGBufferHandle mLightReaches{};
        FGBufferHandle mLightDetails{};
        FGBufferHandle mLightLists{};
        FGBufferHandle mLightIndices{};
        FGBufferHandle mLightGrid{}; /**< LightGridFrame; CameraData::mLights points at it */
        FGTextureHandle mLightProfiles{}; /**< the IES profiles of the world's lights, a slice each */

        FGPipelineHandle mAabbGenPipeline{};

        core::u32 mActiveLightCount{};
    };

    /** Declares what a pass needs to light surfaces: the light list, its grid, their record and the lights' profiles. */
    auto ReadLights( FGTask &task, const FrameGraph &graph ) -> void;

    /** Draws depth and identifiers before shading, and sorts the lights into a grid. */
    class PrepassModule {
    public:
        /** What the frame graph calls its passes, by what they do. */
        static constexpr core::cstr kPassGroup{ "Geometry" };
        static constexpr core::cstr kLightPassGroup{ "Light culling" };
        static constexpr core::cstr kTablePassGroup{ "Lookup tables" };

        explicit PrepassModule( renderer::rhi::RenderResolution resolution );

        /** Gathers the world's lights, if they changed, before the frame is planned. */
        auto PrepareLights() -> void;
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

        /** After GeometryModule::RegisterClusterCulling: draws what it found into the same targets. */
        auto RegisterClusterDepth( FrameGraph &graph, VirtualPhase phase ) -> void;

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

        MKT_NODISCARD auto GetLightStatistics() const -> const ClusterListStatistics &;
        MKT_NODISCARD auto GetFractalBrownianMotionParameters() const -> FractalBrownianMotionParameters;

    private:
        // [Internal usage]

        // Replaces the rasterized G-buffer pass when the visibility buffer is enabled.

        // One depth ( or visibility ) raster of a camera stream.
        auto RegisterDepthStream( FrameGraph &graph, const char *name, GeometryStream stream, bool clear ) -> void;

        // The clusters that VirtualCulling sorts out as small.
        auto RegisterSmallClusters( FrameGraph &graph, VirtualPhase phase ) -> void;

        auto SetupLightList( TransferContext &ctx, const PrepassModuleInfo &info, eastl::optional<core::u32> sunLight ) -> void;

        /** The part all views of a world share. */
        auto PrepareWorld() -> void;

        /** Gives every profile of the world a slice, and keeps the slices of those that had one. */
        auto AssignProfileSlices() -> void;
        auto UploadProfiles( TransferContext &context, FGTextureHandle texture ) -> void;
        MKT_NODISCARD auto FindProfileSlice( const eastl::shared_ptr<const IesProfile> &profile ) const -> eastl::optional<core::u32>;
        auto RankShadowLamps() -> void;

    private:
        const scene::World *mScene{};
        const scene::Camera *mCamera{};

        core::u32 mSunCount{};
        core::u32 mViewLightCount{};
        core::u32 mActiveLights{};

        bool mGBufferGeometryEnabled{ true };
        bool mVisibilityBufferRequested{};

        eastl::vector<LightParameters> mLights{};
        eastl::vector<core::u32> mLightObjects{}; // the actor of each
        eastl::vector<core::u32> mLightBodies{};  // WorldLightData::mBodyIDs of each
        eastl::vector<eastl::pair<core::f32, core::u32>> mShadowLamps{};// scratch of RankShadowLamps
        eastl::vector<core::usize> mCaptureLights{};// scratch of SetupLightList
        eastl::vector<LightReach> mLightReaches{};
        eastl::vector<LightDetails> mLightDetails{};
        ClusterLists mLightLists{};

        // By slice; empty where no light of the world has one.
        eastl::array<eastl::shared_ptr<const IesProfile>, kMaxLightProfiles> mProfileSlices{};
        bool mAreProfilesChanged{};
        bool mHasTooManyProfiles{};

        FractalBrownianMotionParameters mFractalBrownianMotionParameters{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_PREPASS_MODULE_HH
