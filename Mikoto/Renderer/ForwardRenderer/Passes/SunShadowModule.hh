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


#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_SUN_SHADOW_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_SUN_SHADOW_MODULE_HH

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>

namespace mikoto::renderer {

    class RayTracingModule;

    /** Meters that small shadows from the picture itself reach at most. */
    inline constexpr core::f32 kMaximumContactShadow{ 1.0f };

    /** The images of one sun; SunShadowModule. */
    struct SunShadowImages {
        FGTextureHandle mVisibility{}; /**< from the maps or from rays, with the width of the shadow's edge */

        // With rays, which are averaged over frames.
        FGTextureHandle mAccumulated{};
        FGTextureHandle mHistory{};
    };

    /** What the traced shadows of the suns share. */
    struct SunShadowInfo {
        eastl::array<SunShadowImages, kSunLayers> mSuns{};
        FGBufferHandle mRayFrame{}; /**< SunShadowRayFrame of base/SunShadowRays.slang */
    };

    /**
     * Works out how much of the sun every pixel sees, once, before anything is shaded: from the shadow maps or from
     * rays, smoothed as wide as the shadow's edge is there, with small shadows that maps are too coarse for from a short
     * walk through the depth buffer. Shading reads the result ( ShadowMapInfo::mSunLayers ); glass, water and the
     * samples of a pixel that show something else look up the maps themselves.
     */
    class SunShadowModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Shadows" };

        explicit SunShadowModule( core::uint2 size );

        auto SetScene( const scene::World *scene ) -> void;
        /** Whether the maps' filter or rays leave grain to smooth. */
        auto SetSoftShadows( bool enabled ) -> void;
        /** Whether something averages the picture over frames, which then hides a changing pattern. */
        auto SetAveraged( bool enabled ) -> void;
        /** Meters that contact shadows reach; 0 turns them off. */
        auto SetContactLength( core::f32 meters ) -> void;
        /** The next frame has nothing to average with. */
        auto ResetHistory() -> void;

        /** Before the shadow records, which name the layers. After grass, whose blades get one of their own. */
        auto CreateLayers( FrameGraph &graph, bool usesRays ) -> void;
        /** After everything that casts into the maps. @p rays Traces the shadows if there is one, and after its scene is built. */
        auto RegisterPasses( FrameGraph &graph, RayTracingModule *rays ) -> void;

        /** Gives the images of this frame's suns their full size. */
        auto PrepareImages( FGResourcePreparationContext &context, const core::Blackboard &blackboard ) const -> void;

    private:
        // [Internal usage]
        MKT_NODISCARD auto HasSun( core::u32 sun ) const -> bool;
        MKT_NODISCARD auto HasGround() const -> bool;

        auto RegisterRays( FrameGraph &graph, RayTracingModule &rays ) -> void;
        auto RegisterEvaluation( FrameGraph &graph, core::u32 sun ) -> void;
        auto RegisterAccumulation( FrameGraph &graph, core::u32 sun ) -> void;
        auto RegisterFinish( FrameGraph &graph, core::u32 sun ) -> void;

    private:
        core::uint2 mSize{};
        const scene::World *mScene{};
        const RayTracingModule *mRays{};

        bool mIsSoft{};
        bool mIsAveraged{};
        core::f32 mContactLength{ 0.2f };
        core::u32 mFrame{};

        eastl::array<bool, kSunLayers> mHasHistory{};

        FGPipelineHandle mEvaluatePipeline{};
        FGPipelineHandle mAccumulatePipeline{};
        FGPipelineHandle mFinishPipeline{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_SUN_SHADOW_MODULE_HH
