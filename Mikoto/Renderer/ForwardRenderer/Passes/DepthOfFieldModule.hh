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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_DEPTH_OF_FIELD_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_DEPTH_OF_FIELD_MODULE_HH

#include <EASTL/array.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Core/CameraLens.hh>
#include <Renderer/Core/FrameGraph.hh>

#include <Scene/Camera.hh>

namespace mikoto::renderer {

    /** How many samples the blur takes. */
    enum class DepthOfFieldQuality {
        eOff,
        eLow,
        eMedium,
        eHigh,
        eCinematic,
    };

    /** The blurred picture in the graph. */
    struct DepthOfFieldModuleInfo {
        FGTextureHandle mColor{}; /**< the scene after depth of field, or the scene itself when quality is off */
        bool mVisualized{};      /**< this frame's colour shows the blur amounts instead */
    };

    /**
     * Raster depth of field after "A Life of a Bokeh" ( Guillaume Abadie, SIGGRAPH 2018 ), the method
     * of Unreal's cinematic depth of field:
     *
     *   scene colour + depth -> half resolution with its blur -> highlights leave as sprites -> mips
     *                        -> tiles: the blur that reaches each 8x8 pixels
     *   mips + tiles         -> foreground and background gathers -> median -> sprites added back
     *   scene + both layers  -> full resolution, with a fill behind blurred foreground edges
     *
     * A camera that turns the effect off keeps the passes registered but only copies; quality off
     * registers nothing and passes the scene on.
     *
     * https://advances.realtimerendering.com/s2018/index.htm
     */
    class DepthOfFieldModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Depth of field" };

        explicit DepthOfFieldModule( rhi::RenderResolution resolution );

        auto SetCamera( const scene::Camera *camera ) -> void;
        /** The distance in focus this frame ( CameraFocusTracker ). */
        auto SetFocusDistance( core::f32 meters ) -> void;
        auto RegisterPasses( FrameGraph &graph, bool enabled ) -> void;
        /** @param visualize Shows how much each pixel is blurred instead ( FinalImageType::eDepthOfField ). */
        auto SetQuality( DepthOfFieldQuality quality, bool visualize ) -> void;
        auto SetExposure( core::f32 exposure ) -> void;

        /** Whether this frame's camera blurs anything. */
        MKT_NODISCARD auto IsActive() const -> bool;

        MKT_NODISCARD auto GetReading() const -> FocusReading;

    private:
        // [Internal types]

        // Level 0 is the half-resolution colour without its sprites, the others halve it further.
        static constexpr core::u32 kSourceLevels{ 4 };

        struct Resources {
            FGTextureHandle mScene{};
            FGTextureHandle mDepth{};

            FGBufferHandle mFrame{};    // DepthOfFieldFrame, then the kernel
            FGBufferHandle mArguments{};// SpriteArguments
            FGBufferHandle mSprites{};

            FGTextureHandle mHalf{};// half-resolution colour and blur
            eastl::array<FGTextureHandle, kSourceLevels> mSource{};
            FGTextureHandle mTiles{};

            FGTextureHandle mForeground{};
            FGTextureHandle mBackground{};
            FGTextureHandle mOcclusion{};// how far the visible background blur is, for its sprites
            FGTextureHandle mHoleFill{};
            FGTextureHandle mResult{};
        };

    private:
        // [Internal usage]
        auto RegisterFrame( FrameGraph &graph ) -> void;
        auto RegisterTiles( FrameGraph &graph ) -> void;
        auto RegisterSource( FrameGraph &graph ) -> void;
        auto RegisterLayers( FrameGraph &graph ) -> void;
        auto CreateResources( FrameGraph &graph ) -> void;
        auto RegisterSprites( FrameGraph &graph ) -> void;
        auto RegisterRecombine( FrameGraph &graph ) -> void;

    private:
        const scene::Camera *mCamera{};
        core::f32 mFocusDistance{ scene::DepthOfFieldSettings{}.mFocusDistance };
        core::uint2 mSize{};
        core::uint2 mHalfSize{};
        bool mVisualize{};
        core::f32 mExposure{ 1.0f };
        DepthOfFieldQuality mQuality{ DepthOfFieldQuality::eHigh };
        Resources mResources{};
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_DEPTH_OF_FIELD_MODULE_HH
