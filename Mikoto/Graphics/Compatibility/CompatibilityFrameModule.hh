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

#ifndef MIKOTO_GRAPHICS_COMPATIBILITY_FRAME_MODULE_HH
#define MIKOTO_GRAPHICS_COMPATIBILITY_FRAME_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FGTypes.hh>

#include <Graphics/Modules/Gui/CanvasStream.hh>
#include <Graphics/Modules/Lighting/ProbeVolumes.hh>

#include <Rhi/Types.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class CompatibilityAtmosphereModule;
    class CompatibilityEnvironmentModule;
    struct CompatibilityFrameConstants;
    struct CompatibilityTargets;
    class FGTask;
    class FrameGraph;
    class RasterContext;

    // =================================================
    // What a module is
    // =================================================

    /** What the scene pass has bound for everyone who draws in it. */
    struct CompatibilitySceneInputs {
        const CompatibilityTargets &mTargets;
        const CompatibilityEnvironmentModule &mEnvironment;
        const CompatibilityFrameConstants &mFrame;
    };

    /** What IViewFeature is for the forward renderer: a part of the compatibility renderer that lives in another module
     * ( particles ). The renderer makes one per view and never names it. */
    class ICompatibilityFeature {
    public:
        /** Creates pipelines and adds the passes that come before the scene. */
        virtual auto Register( FrameGraph &graph ) -> void = 0;

        /** What Draw reads, for the scene pass. */
        virtual auto DeclareReads( FGTask &task ) const -> void = 0;

        /** Gathers the frame. Without a world or a camera there is nothing to draw. */
        virtual auto Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera ) -> void = 0;

        /** After the scene's meshes, blended over them. */
        virtual auto Draw( RasterContext &context, const CompatibilitySceneInputs &scene ) const -> void = 0;

        virtual ~ICompatibilityFeature() = default;
    };

    using CompatibilityFeatureFactory = eastl::function<eastl::unique_ptr<ICompatibilityFeature>()>;

    /** The features modules register at startup, by name, in registration order. */
    class CompatibilityFeatureRegistry final {
    public:
        static auto Unregister( eastl::string_view name ) -> void;

        /** Adds a feature to every view made from now on. */
        static auto Register( eastl::string_view name, CompatibilityFeatureFactory factory ) -> void;

        /** One of every registered feature, for a new view. */
        MKT_NODISCARD static auto Create() -> eastl::vector<eastl::unique_ptr<ICompatibilityFeature>>;
    };

    // =================================================
    // What passes share
    // =================================================

    inline constexpr rhi::Format kCompatibilitySceneFormat{ rhi::Format::eRGBA16_FLOAT };
    inline constexpr rhi::Format kCompatibilityDepthFormat{ rhi::Format::eD32 };
    inline constexpr rhi::Format kCompatibilityOutputFormat{ rhi::Format::eBGRA8_UNORM };
    inline constexpr rhi::Format kCompatibilitySelectionFormat{ rhi::Format::eRG32_UINT };
    inline constexpr rhi::Format kCompatibilityShadowFormat{ rhi::Format::eR32_FLOAT };
    inline constexpr core::u32 kFullscreenTriangleVertexCount{ 3 };

    /** Matches CompatibilityOutline_Frag.slang; further styles share the last one. */
    inline constexpr core::u32 kMaxCompatibilityOutlineStyles{ 32 };

    /** Fixed slots shared by the compatibility shaders (Shaders/compatibility/slang). */
    inline constexpr core::u32 kCompatibilityFrameSlot{};// CompatibilityFrame.slang ( b0 )

    // CompatibilityFullscreen_Vert.slang and the fullscreen fragment shaders.
    inline constexpr core::u32 kFullscreenParameterSlot{};
    inline constexpr core::u32 kFullscreenSourceSlot{ 1 };
    inline constexpr core::u32 kFullscreenSamplerSlot{ 2 };
    inline constexpr core::u32 kFullscreenExtraSourceSlot{ 3 };

    /** The compatibility renderer's graph resources. Sizes are fixed per graph: a new
     * resolution, shadow quality or effect set rebuilds the graph.
     */
    struct CompatibilityTargets {
        rhi::Extent2D mSize{};
        core::u32 mShadowResolution{}; /**< Of one cascade. */

        // Scene.
        FGTextureHandle mSceneColor{};
        FGTextureHandle mSceneDepth{};

        // Sun shadow: the cascades are tiles of one map.
        FGTextureHandle mShadowMap{};
        FGTextureHandle mShadowDepth{};

        // Selection.
        FGTextureHandle mSelection{}; /**< Entity IDs and the highlight mask ( editor overlays only ). */
        FGTextureHandle mSelectionDepth{};

        FGTextureHandle mBloom{}; /**< Light spread from bright places ( when enabled ). */

        // Final image.
        FGTextureHandle mToneMapped{};
        FGTextureHandle mSmaaEdges{};
        FGTextureHandle mSmaaWeights{};
        FGTextureHandle mSmaa{}; /**< The picture with smooth edges ( when enabled ). */
        FGTextureHandle mAberration{}; /**< Chromatic aberration ( when enabled ). */
        FGTextureHandle mOutline{}; /**< Scene outlines and the selection. */

        FGTextureHandle mFallback{}; /**< White texel bound in every unused texture slot. */
        FGTextureHandle mBrdfLut{};
        FGTextureHandle mEnvironmentLighting{};

        // The atmosphere ( CompatibilityAtmosphereModule ).
        FGTextureHandle mAtmosphereTransmittance{};
        FGTextureHandle mAtmosphereScattering{};
        FGTextureHandle mAtmosphereSky{}; /**< Panorama the skybox and the image lighting read. */

        FGSamplerHandle mClampSampler{};
        FGSamplerHandle mMaterialSampler{};

        bool mSmaaEnabled{};
        bool mAberrationEnabled{};
        bool mBloomEnabled{};
    };

    /** A fullscreen pipeline drawn by CompatibilityFullscreen_Vert.slang with the fixed
     * fullscreen slots: parameters, a source, its sampler and an optional second source.
     */
    MKT_NODISCARD auto CreateCompatibilityFullscreenPipeline( FrameGraph &graph, eastl::string_view name,
        eastl::string_view fragmentShader, rhi::Format output, bool extraSource = false ) -> FGPipelineHandle;

    /** Clears a whole target ( and an optional depth target ) and begins rendering to it, with the viewport over it. */
    auto BeginCompatibilityTarget( RasterContext &context, FGTextureHandle color, FGTextureHandle depth,
        rhi::Extent2D size, const rhi::Color &clear = {} ) -> void;

    /** The same over what the targets hold already. */
    auto ContinueCompatibilityTarget( RasterContext &context, FGTextureHandle color, FGTextureHandle depth, rhi::Extent2D size ) -> void;

    /** Quads over a target of the view's size. */
    MKT_NODISCARD auto MakeCompatibilityCanvasDraw( const CompatibilityTargets &targets, const FixedCanvasPart &part,
        const FixedCanvasPipelines &pipelines ) -> FixedCanvasDraw;

    /** Runs a pass in this frame, or leaves it out. */
    auto SetPassEnabled( FrameGraph &graph, eastl::string_view pass, bool isEnabled ) -> void;

    // =================================================
    // The frame
    // =================================================

    /** Matches CompatibilityFrame.slang. */
    enum class CompatibilityLightType : core::u32 {
        eDirectional,
        ePoint,
        eSpot,
    };

    /** A light as the compatibility renderer's shaders read it. */
    struct CompatibilityLight {
        core::float4 mPositionType{}; /**< Position, CompatibilityLightType in W. */
        core::float4 mDirectionRadius{};
        core::float4 mRadiance{};
        core::float4 mSpot{}; /**< Inner and outer cut-off. */
    };

    /** Fog as the compatibility renderer's shaders read it: even, or thinner with height. */
    struct CompatibilityFog {
        core::float4x4 mWorldToLocal{ 1.0f }; /**< a box of side one, or the sphere in it */
        core::float4 mExtinction{}; /**< Per metre; CompatibilityFogShape in W. */
        core::float4 mScattering{}; /**< Per metre; the phase function's anisotropy in W. */
        core::float4 mHeight{}; /**< Falloff per metre ( 0: even ), the height where density is one, and how far the fog reaches. */
    };

    enum class CompatibilityFogShape : core::u32 {
        eEverywhere,
        eBox,
        eSphere,
    };

    inline constexpr core::usize kCompatibilityMaxFogs{ 4 };
    inline constexpr core::usize kCompatibilityMaxLights{ 32 };
    inline constexpr core::usize kCompatibilityShadowCascades{ 4 };

    using CompatibilityShadowMatrices = eastl::array<core::float4x4, kCompatibilityShadowCascades>;

    /** The frame constant buffer ( CompatibilityFrame.slang, slot kCompatibilityFrameSlot ). */
    struct alignas( 16 ) CompatibilityFrameConstants {
        // The view.
        core::float4x4 mViewProjection{ 1.0f };
        core::float4x4 mInverseSkyViewProjection{ 1.0f };
        core::float4 mCameraPosition{};

        core::float4 mEnvironment{}; /**< Strength, sky blur, last source mip, source kind. */

        // Lights and the shadow of one of them.
        core::uint4 mLighting{}; /**< Light count, 1-based shadow-casting light ( 0: none ), fog count. */
        eastl::array<CompatibilityLight, kCompatibilityMaxLights> mLights{};
        CompatibilityShadowMatrices mShadowViewProjections{}; /**< Nearest first, tiles of one 2x2 map. */

        // The atmosphere's sun.
        core::float4 mSun{}; /**< Direction toward it, angular radius in W. */
        core::float4 mSunRadiance{}; /**< Of its disk. */

        ProbeVolumeShape mProbes{}; /**< Baked light where the camera is; without bricks there is none. */
        eastl::array<CompatibilityFog, kCompatibilityMaxFogs> mFogs{};
    };

    /** Gathers the camera, the active scene lights and fog into the frame constants. */
    class CompatibilityFrameModule {
    public:
        auto Prepare( const scene::World *scene, const scene::Camera *camera, const core::float4 &environment,
            const CompatibilityAtmosphereModule &atmosphere, const CompatibilityShadowMatrices &shadowMatrices, core::u32 shadowLight, const ProbeVolumeShape &probes ) -> void;

        MKT_NODISCARD auto GetConstants() const -> const CompatibilityFrameConstants & { return mConstants; }

    private:
        // [Internal usage]
        auto GatherLights( const scene::World &scene, const CompatibilityAtmosphereModule &atmosphere ) -> void;
        auto GatherFogs( const scene::World &scene ) -> void;

    private:
        CompatibilityFrameConstants mConstants{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_COMPATIBILITY_FRAME_MODULE_HH
