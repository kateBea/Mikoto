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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_MOUSE_PICKING_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_MOUSE_PICKING_MODULE_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/ActorMaskPass.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    /** Resources of the picking pass. */
    struct MousePickingModuleInfo {
        FGTextureHandle mColorImage{};
        FGTextureHandle mDepthImage{};
        FGBufferHandle mReadBackBuffer{};

        FGPipelineHandle mPipeline{};
    };

    /** A rectangle of pixels to read back. */
    struct ReadRegion {
        core::f32 mX{};
        core::f32 mY{};
        core::f32 mWidth{};
        core::f32 mHeight{};
    };

    /** A mouse position and the viewport it is in. */
    struct ReadPixelViewportInfo {
        core::f32 mX{};
        core::f32 mY{};
        core::f32 mViewportX{};
        core::f32 mViewportY{};
        core::f32 mViewportWidth{};
        core::f32 mViewportHeight{};
    };

    /** Finds the actor under the mouse, and draws outlines around the selection. */
    class MousePickingModule final : public core::RevisionTracked {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Selection" };

        explicit MousePickingModule( rhi::RenderResolution resolution );

        /** The ID image and its readback. Register after everything the actor drawers read. */
        auto RegisterSelectionBuffer( FrameGraph &graph ) -> void;

        auto SetScene( const scene::World *world ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;
        auto SetGeometryManager( GeometryModule &geometry ) -> void;

        /** Draws actors that aren't meshes; takes the view's drawers. */
        MKT_NODISCARD auto GetMaskPass() -> ActorMaskPass &;

        auto Invalidate() -> void;
        auto CancelPendingPick() -> void;
        /** @param behind actors to look through, to reach what they cover. */
        auto RequestPixel( const ReadPixelViewportInfo &viewport, eastl::span<const core::u64> behind = {} ) -> bool;

        /** Tints the actor under a dragged texture or material. Register after presentation. */
        auto RegisterDropHover( FrameGraph &graph ) -> void;

        /** The actor to tint, or 0 for none. The ID image is redrawn every frame meanwhile. */
        auto SetDropHover( core::u32 id ) -> void;

        /** Returns the completed pick result and clears it. */
        MKT_NODISCARD auto GetPickResult() -> eastl::optional<core::u32>;

        MKT_NODISCARD auto ReadPixel( core::u32 x, core::u32 y ) const -> core::u32;
        MKT_NODISCARD auto ReadPixel( const ReadPixelViewportInfo &viewport ) const -> core::u32;

        MKT_NODISCARD auto ReadRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32>;

    private:
        // [Internal types]
        struct PickingPixel {
            core::u32 mX{};
            core::u32 mY{};
        };

    private:
        // [Internal usage]
        auto GatherActors( ActorMask &mask ) -> void;

        MKT_NODISCARD auto IsDrawnThisFrame() const -> bool;
        MKT_NODISCARD static auto MapPickingPixel(
            const ReadPixelViewportInfo &viewport,
            core::u32 width, core::u32 height ) -> eastl::optional<PickingPixel>;

    private:
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        // The view.
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};
        GeometryModule *mGeometry{};
        ActorMaskPass mMaskPass;

        ReadRegion mReadRegion{};
        eastl::vector<core::u32> mData{};
        eastl::optional<core::u32> mPickResult{};
        eastl::optional<PickingPixel> mQueuedPick{};
        ankerl::unordered_dense::set<core::u64> mBehind{};// looked through by the queued pick

        core::u64 mReadbackGeneration{};
        bool mIsReadbackDone{};
        bool mIsReadbackInFlight{};
        core::u32 mDropHover{};
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_MOUSE_PICKING_MODULE_HH
