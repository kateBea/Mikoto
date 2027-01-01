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

#ifndef MIKOTO_GRAPHICS_SELECTION_MODULE_HH
#define MIKOTO_GRAPHICS_SELECTION_MODULE_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/VirtualCulling.hh>
#include <Graphics/Modules/Overlays/OutlineSet.hh>

#include <Rhi/Types.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    struct RenderGraphKey;
    struct ViewFrame;

    // =================================================
    // Masks of actors
    // =================================================

    /**
     * Draws chosen actors into an integer target, whatever they are made of: meshes by instance,
     * sprites, tile maps, text and world UI as quads, and the rest through the actor drawers.
     * Meshes that the picture shows as clusters can be drawn as such here, too: those that only
     * stand in for them have another shape.
     * The pick IDs and both outlines are such masks.
     */
    class ActorMaskPass final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Selection" };

        /** One draw of the mask. */
        struct Description {
            eastl::string_view mName{ "Draw" };
            FGTextureHandle mTarget{};
            FGTextureHandle mDepth{}; /**< none: no depth test, the last draw wins */
            rhi::Multisampling mSamples{ rhi::Multisampling::eMsaaX1 };

            // Cleared first, or drawn over.
            bool mClearTarget{ true };
            bool mClearDepth{ true };

            /** Asked before every frame, when set: whether to draw at all ( FGTask::RunsWhen ). */
            eastl::function<bool()> mIsNeeded{};
        };

        /** @param name prefixes the passes and resources, so several masks share a graph. */
        ActorMaskPass( eastl::string_view name, rhi::RenderResolution resolution );

        auto Prepare( const ViewFrame &frame ) -> void;

        auto SetGeometryManager( GeometryModule &geometry ) -> void;

        /** Whether meshes are drawn from their clusters where they have some; before Register. */
        auto SetClustersEnabled( bool enabled ) -> void;

        /** The drawers of terrain, water and hair; they must outlive the graph. */
        auto SetDrawers( eastl::vector<const IActorDrawer *> drawers ) -> void;

        /** Registers the uploads.
         * @param isNeeded Asked before every frame ( FGTask::RunsWhen ); nothing is gathered or drawn without it.
         * @param gather Fills the mask in every frame that needs it. */
        auto Register( FrameGraph &graph, eastl::function<bool()> isNeeded, eastl::function<void( ActorMask & )> gather ) -> void;

        /** Registers a draw of the mask, after Register; one mask can be drawn several times. */
        auto RegisterDraw( FrameGraph &graph, const Description &description ) -> void;

    private:
        // [Internal types]

        // One mesh instance. Matches ActorInstance in base/ActorMask_Helpers.slang.
        struct Instance {
            core::u32 mSlot{};
            core::u32 mValue{};
        };

        struct DrawerPipeline {
            const IActorDrawer *mDrawer{};
            FGPipelineHandle mPipeline{};
        };

    private:
        // [Internal usage]
        auto GatherMeshes( const GeometrySceneInfo &scene ) -> void;
        auto GatherQuads( TransferContext &context ) -> void;
        auto UploadMarks( TransferContext &context ) -> void;
        auto RegisterClusterCulling( FrameGraph &graph ) -> void;

        auto DrawMeshes( RasterContext &context, const core::Blackboard &blackboard, FGPipelineHandle pipeline ) const -> void;
        auto DrawClusters( RasterContext &context, const core::Blackboard &blackboard, FGPipelineHandle pipeline, bool hasDepth ) const -> void;
        auto DrawQuads( RasterContext &context, const core::Blackboard &blackboard, FGPipelineHandle pipeline ) const -> void;

        MKT_NODISCARD auto GetName( eastl::string_view name ) const -> eastl::string;
        MKT_NODISCARD auto GetPipeline( eastl::string_view name, const Description &description ) const -> FGPipelineDescription;

    private:
        eastl::string mName{};
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        // The view.
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};
        GeometryModule *mGeometry{};
        eastl::vector<const IActorDrawer *> mDrawers{};

        // This frame's mask.
        eastl::function<bool()> mIsNeeded{};
        eastl::function<void( ActorMask & )> mGather{};
        ActorMask mMask{};
        BufferUploadBatch mUploads{};
        eastl::vector<Instance> mInstances{};
        eastl::vector<DrawIndexedIndirectCommand> mDraws{};
        eastl::vector<ActorQuad> mQuads{};

        // Meshes that are drawn from their clusters.
        VirtualCulling mClusters{};
        bool mClustersEnabled{};
        eastl::vector<core::u32> mMarks{};         /**< how many slots follow, then the value of each */
        eastl::vector<core::u32> mUploadedMarks{};
        eastl::vector<core::u32> mClusterValues{}; /**< the different values in it, ascending */

        // Graph resources.
        FGBufferHandle mDrawBuffer{};
        FGBufferHandle mInstanceBuffer{};
        FGBufferHandle mQuadBuffer{};
        FGBufferHandle mMarkBuffer{};
    };

    // =================================================
    // What is under the pointer
    // =================================================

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

        auto Prepare( const ViewFrame &frame ) -> void;

        auto SetGeometryManager( GeometryModule &geometry ) -> void;

        /** Draws actors that aren't meshes; takes the view's drawers. */
        MKT_NODISCARD auto GetMaskPass() -> ActorMaskPass &;

        auto Invalidate() -> void;
        auto CancelPendingPick() -> void;
        /** @param behind actors to look through, to reach what they cover. */
        auto RequestPixel( const ReadPixelViewportInfo &viewport, eastl::span<const core::u64> behind = {} ) -> bool;

        /** Tints the actor under a dragged texture or material. Register after presentation. */
        auto RegisterDropHover( FrameGraph &graph ) -> void;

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

    // =================================================
    // Outlines
    // =================================================

    /**
     * Draws the outlines of one OutlineSet over the presented image. A view has two of these: the
     * scene's OutlineComponents and, above them, the editor's selection.
     *
     * Adapts Ben Golus's antialiased silhouette and separable jump flood
     * ( https://gist.github.com/bgolus/a18c1a3fc9af2d73cc19169a809eb195 ):
     *
     *   mask     group and style of every outlined actor, without depth testing ( ActorMaskPass )
     *   visible  the same actors again, tested against the scene's depth
     *   resolve  the mask's top group per pixel, its style, its share of the samples and how far
     *            away it is where it is visible
     *   seeds    subpixel positions of each group's edges
     *   flood    the nearest seed of every pixel, in jumps of decreasing powers of two
     *   overlay  distance to that seed against the width of its style, faded where something
     *            stands in front of the edge or of the line itself
     *
     * The mask keeps the actors whole, so a wall in front of one never gets a line of its own.
     * Every pass returns early while the set is empty; the visible ones also while every line
     * shows through what is in front of it.
     */
    class OutlineModule final {
    public:
        auto Prepare( const ViewFrame &frame ) -> void;

        /** What stays for the graph's life; before the passes are registered. */
        auto Configure( const RenderGraphKey &key ) -> void;

        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Selection" };

        /** @param name prefixes the passes and resources, so both instances share a graph. */
        OutlineModule( eastl::string_view name, rhi::RenderResolution resolution );

        /** Mask, seeds and distances. Register after the scene's geometry and the camera. */
        auto RegisterMasks( FrameGraph &graph, rhi::Multisampling samples ) -> void;

        /** The lines, over the final image. Register after presentation, before its transition. */
        auto RegisterOverlay( FrameGraph &graph ) -> void;

        /** What is outlined; filled before every frame. */
        MKT_NODISCARD auto GetSet() -> OutlineSet &;

        /** Draws the outlined actors; takes the view's scene, camera, geometry and drawers. */
        MKT_NODISCARD auto GetMaskPass() -> ActorMaskPass &;

    private:
        // [Internal usage]
        auto RegisterStyles( FrameGraph &graph ) -> void;
        auto RegisterMask( FrameGraph &graph, rhi::Multisampling samples ) -> void;
        auto RegisterVisibleActors( FrameGraph &graph ) -> void;
        auto RegisterResolve( FrameGraph &graph, rhi::Multisampling samples ) -> void;
        auto RegisterSeeds( FrameGraph &graph ) -> void;
        auto RegisterJumpFlood( FrameGraph &graph ) -> void;

        auto BeginRender( RasterContext &context, FGTextureHandle target, FGPipelineHandle pipeline,
            rhi::Color clear, rhi::LoadOp load = rhi::LoadOp::eClear ) const -> void;

        MKT_NODISCARD auto NeedsVisibleActors() const -> bool;
        MKT_NODISCARD auto CreateTarget( FrameGraph &graph, eastl::string_view name, rhi::Format format,
            rhi::Multisampling samples = rhi::Multisampling::eMsaaX1 ) const -> FGTextureHandle;
        MKT_NODISCARD auto CreatePipeline( FrameGraph &graph, eastl::string_view name, core::cstr fragment,
            rhi::Format format, bool blend = false ) const -> FGPipelineHandle;
        MKT_NODISCARD auto GetName( eastl::string_view name ) const -> eastl::string;

    private:
        eastl::string mName{};
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        // What is outlined.
        OutlineSet mSet{};
        ActorMaskPass mMaskPass;
        BufferUploadBatch mUploads{};

        // Graph resources.
        FGBufferHandle mStyleBuffer{};
        FGTextureHandle mMask{};
        FGTextureHandle mVisibleActors{};
        FGTextureHandle mVisibleDepth{};
        FGTextureHandle mSilhouette{};
        eastl::array<FGTextureHandle, 2> mSeeds{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_SELECTION_MODULE_HH
