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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_ACTOR_MASK_PASS_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_ACTOR_MASK_PASS_HH

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/ActorMask.hh>
#include <Renderer/Core/ActorQuads.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/VirtualCulling.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::renderer {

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

        auto SetScene( const scene::World *world ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;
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
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_ACTOR_MASK_PASS_HH
