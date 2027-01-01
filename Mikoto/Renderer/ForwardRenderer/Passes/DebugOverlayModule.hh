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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_DEBUG_OVERLAY_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_DEBUG_OVERLAY_MODULE_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Physics/PhysicsDebugRenderer.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::scene {
    class World;
    class Camera;
}

namespace mikoto::renderer {

    /** An end of a line. */
    struct DebugVertex {
        /** In the world; w is the line's width, in line widths of the view. */
        core::float4 mPosition{ 0.0f, 0.0f, 0.0f, 1.0f };
        core::float4 mColor{};
    };

    /** A line in the world. */
    struct DebugLine {
        DebugVertex mFrom{};
        DebugVertex mTo{};
    };

    /** What is drawn of the wind. */
    enum class WindDebugView : core::u8 {
        eDisabled,
        eBounds,
        eBoundsAndVelocity
    };

    /** Which helpers the viewport draws, such as bounds, light ranges and camera frustums. */
    struct SceneVolumeSettings {
        bool mShowBounds{};
        WindDebugView mWindDebugView{ WindDebugView::eDisabled };

        // Cameras and lights.
        bool mShowCameraFrustums{};
        bool mShowPointLightRanges{};
        bool mShowSpotLightRanges{};

        /** Every audio listener; the selected actor's shows without it. */
        bool mShowAudioListeners{};

        /** Where can be walked, and everybody's way; those of the selected actor show without it. */
        bool mShowNavigation{};

        bool mSelectedOnly{ true };
        core::u64 mSelectedEntity{};

        core::float2 mGameViewport{};
        float mLineWidth{ 2.0f };
    };

    /** Draws lines and shapes over the scene: volumes, the physics view, and what scripts draw with Debug. */
    class DebugOverlayModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Debug views" };

        explicit DebugOverlayModule( rhi::RenderResolution resolution );

        auto SetMultisampling( rhi::Multisampling multisampling ) -> void;

        auto SetScene( const scene::World *scene ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;
        auto SetPostProcessVolumeDebugEnabled( bool enabled ) -> void;

        auto RegisterSceneVolumes( FrameGraph &graph ) -> void;
        auto RegisterPhysicsDebugger( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto GetSceneVolumeSettings() -> SceneVolumeSettings &;
        MKT_NODISCARD auto GetPhysicsSettings() -> physics::PhysicsDebugDrawSettings &;

        MKT_NODISCARD auto GetPhysicsLineCount() const -> core::u32;
        MKT_NODISCARD auto GetDroppedPhysicsLineCount() const -> core::usize;

    private:
        // [Internal constants]
        static constexpr core::usize kMaxVolumeLines{ 64'000 };
        static constexpr core::u32 kLineVertices{ 6 };

    private:
        // [Internal usage]
        MKT_NODISCARD auto IsPhysicsDrawn() const -> bool;

    private:
        // [Internal usage]
        /** The width is in line widths of the view. */
        auto AddLine( const core::float3 &from, const core::float3 &to, const core::float4 &color, core::f32 width = 1.0f ) -> void;
        /** The edges of a box around the middle of @p world. */
        auto AddBox( const core::float3 &halfExtents, const core::float4x4 &world, const core::float4 &color ) -> void;
        /** A line with a head at its end; nothing for a vector without length. */
        auto AddArrow( const core::float3 &from, const core::float3 &vector, const core::float4 &color, core::f32 width = 1.0f ) -> void;

        auto GatherWindAreas() -> void;
        /** Where listeners face, how they move, and the sounds each one hears. */
        auto GatherAudioListeners() -> void;

        /** The edges of the surfaces near the camera, and where who walks is going. */
        auto GatherNavigation() -> void;

        /** The setting, or a surface on the selected actor. */
        MKT_NODISCARD auto ShowsSurfaces() const -> bool;
        /** The setting, or somebody selected who walks. */
        MKT_NODISCARD auto ShowsPaths() const -> bool;

        /** The setting, or a listener on the selected actor. */
        MKT_NODISCARD auto ShowsAudioListeners() const -> bool;
        /** The overlay's own shapes, as its settings ask. */
        MKT_NODISCARD auto ShowsSceneVolumes() const -> bool;
        /** The overlay's shapes or the lines scripts draw. */
        MKT_NODISCARD auto HasVolumeLines() const -> bool;
        auto GatherSceneVolumes() -> void;

    private:
        bool mPostProcessVolumeDebugEnabled{};
        const scene::World *mScene{};
        const scene::Camera *mCamera{};

        SceneVolumeSettings mSceneVolumeSettings{};
        eastl::vector<DebugLine> mVolumeLines{};
        FGBufferHandle mVolumeLinesBuffer{};

        FGBufferHandle mPhysicsLines{};
        core::u32 mPhysicsLineCount{};
        core::u32 mVehicleLineCount{}; /**< behind the others in the same buffer */
        core::usize mDroppedPhysicsLines{};

        physics::PhysicsDebugDrawSettings mPhysicsSettings{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_DEBUG_OVERLAY_MODULE_HH
