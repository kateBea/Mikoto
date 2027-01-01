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
#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_PASS_RESOURCES_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_PASS_RESOURCES_HH

#include <EASTL/string_view.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Gui/FixedCanvasStream.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {
    class FrameGraph;
    class RasterContext;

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
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_PASS_RESOURCES_HH
