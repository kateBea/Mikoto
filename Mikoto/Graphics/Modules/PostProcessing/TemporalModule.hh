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

#ifndef MIKOTO_GRAPHICS_TEMPORAL_MODULE_HH
#define MIKOTO_GRAPHICS_TEMPORAL_MODULE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Modules/PostProcessing/EffectSettings.hh>

#include <Rhi/Types.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class ComputeContext;
    struct ViewFrame;
    enum class DisplayEncoding : core::u32;

    // =================================================
    // Temporal anti-aliasing
    // =================================================

    /** What temporal anti-aliasing keeps and makes. */
    struct TemporalModuleInfo {
        FGBufferHandle mFrame{};

        /** The scene before water, glass and particles; what they changed settles faster. */
        FGTextureHandle mOpaqueColor{};

        /** RGBA16F: how far each pixel's surface came in uv, then the distance it had. */
        FGTextureHandle mMotion{};
        FGTextureHandle mDistance{};
        FGTextureHandle mPreviousDistance{};

        /** Scene-linear color; alpha is how many frames it is worth. */
        FGTextureHandle mResolved{};
        FGTextureHandle mHistory{};

        // For NVIDIA's network: the depth buffer, motion in pixels, the exposure in one pixel, and what it
        // makes of the picture.
        FGTextureHandle mNetworkDepth{};
        FGTextureHandle mNetworkMotion{};
        FGTextureHandle mNetworkExposure{};
        FGTextureHandle mNetworkColor{};
    };

    /**
     * Temporal anti-aliasing: the film moves by a part of a pixel each frame, and the pictures are
     * averaged along the motion of what they show. Works in scene-linear color before depth of
     * field, so everything after it gets a still picture. DLAA does the same by NVIDIA's network, which
     * keeps the history itself.
     */
    class TemporalModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Anti-aliasing" };

        TemporalModule( rhi::RenderResolution resolution, TemporalQuality quality, bool usesNetwork );

        /** Chooses this frame's place on the film. @p moves: false for views that show a buffer as it is. */
        auto Prepare( const ViewFrame &frame ) -> void;
        /** The next frame starts from nothing. */
        auto ResetHistory() -> void;

        /** After everything opaque, before water. */
        auto RegisterOpaqueCopy( FrameGraph &graph ) -> void;
        /** Where the camera and everything else was a frame ago, for passes that follow surfaces themselves. Before them, and once. */
        auto RegisterFrameUpload( FrameGraph &graph ) -> void;
        /** How everything on screen moved, after RegisterFrameUpload. What the visibility buffer doesn't know draws its own motion after it. */
        auto RegisterMotionPasses( FrameGraph &graph ) -> void;
        /** After everything that blends over the scene. */
        auto RegisterPasses( FrameGraph &graph ) -> void;

        /** Where this frame's picture lies on the film, in pixels, down positive. */
        MKT_NODISCARD auto GetFilmShift() const -> core::float2;
        /** The same as a matrix, to multiply a projection by from the left. */
        MKT_NODISCARD auto GetFilmShiftMatrix() const -> core::float4x4;

        /** Why the network gave up; empty while it works. */
        MKT_NODISCARD auto GetNetworkError() const -> const eastl::string &;

    private:
        // [Internal usage]
        MKT_NODISCARD auto GetHistorySize() const -> core::uint2;

        auto RegisterResolve( FrameGraph &graph ) -> void;
        auto RegisterOutput( FrameGraph &graph ) -> void;

        auto RegisterNetworkInputs( FrameGraph &graph ) -> void;
        auto RegisterNetwork( FrameGraph &graph ) -> void;
        auto RegisterNetworkOutput( FrameGraph &graph ) -> void;
        auto EvaluateNetwork( ComputeContext &context, FGTextureHandle color, const TemporalModuleInfo &info ) -> void;

    private:
        core::uint2 mSize{};
        TemporalQuality mQuality{};
        bool mUsesNetwork{};

        const scene::World *mScene{};
        const scene::Camera *mCamera{};

        core::f32 mSharpness{};
        core::f32 mExposure{ 1.0f };
        core::float2 mFilmShift{};

        core::u32 mFrameIndex{};
        core::u64 mCutRevision{};
        bool mHasHistory{};

        // The camera a frame ago, without the film's shift.
        core::float4x4 mPreviousTurnedViewProjection{ 1.0f };
        core::float3 mPreviousPosition{};

        FGDenoiserHandle mNetwork{};
        eastl::string mNetworkError{};
        bool mIsNetworkReady{};
        bool mHasNetworkHistory{};
        bool mHasNetworkColor{}; /**< this frame's */
    };

    // =================================================
    // Anti-aliasing of edges
    // =================================================

    // How much two neighbors have to differ for an edge, in display code. PQ spends its code on far
    // brighter pictures, so the same step takes about half of it.
    inline constexpr core::f32 kSmaaThreshold{ 0.1f };
    inline constexpr core::f32 kSmaaPqThreshold{ 0.05f };

    /** SMAA: smooths the edges of one finished picture by their shape ( base/Smaa_Helpers.slang ). */
    class SmaaModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Anti-aliasing" };

        explicit SmaaModule( rhi::RenderResolution resolution );

        /** After tone mapping, before anything that draws over the picture. Replaces GeomShadingModuleInfo::mTonemapColor. */
        auto RegisterPasses( FrameGraph &graph, DisplayEncoding encoding ) -> void;

    private:
        core::uint2 mSize{};

        FGTextureHandle mEdges{};
        FGTextureHandle mWeights{};
    };

    // =================================================
    // Motion blur
    // =================================================

    /** Blurs what moved while the shutter was open, along the motion that TemporalModule finds. */
    class MotionBlurModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Motion blur" };

        explicit MotionBlurModule( rhi::RenderResolution resolution );

        auto Prepare( const ViewFrame &frame ) -> void;

        /** After depth of field; what draws or reads the scene's picture after it gets the blurred one ( DepthOfFieldModuleInfo::mColor ). */
        auto RegisterPasses( FrameGraph &graph ) -> void;

    private:
        // [Internal usage]
        MKT_NODISCARD auto GetTileCount() const -> core::uint2;

    private:
        core::uint2 mSize{};
        core::f32 mShutter{};

        FGTextureHandle mTiles{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_TEMPORAL_MODULE_HH
