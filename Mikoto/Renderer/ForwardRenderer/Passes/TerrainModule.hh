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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_TERRAIN_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_TERRAIN_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/unique_ptr.h>
#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/ActorMask.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/MaterialGraphPayload.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainVirtualTexture.hh>
#include <Renderer/ForwardRenderer/Passes/WaterRefractionModule.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    /** The terrain's resources in the graph. */
    struct TerrainModuleInfo {
        /** The ground ( base/TerrainGrid_Helpers.slang ): every terrain's grid, its heights and its holes. */
        FGBufferHandle mGrids{};
        FGBufferHandle mHeights{};
        FGBufferHandle mHoles{};

        FGPipelineHandle mPipeline{};

        /** Level of detail: node records, the nodes each pass keeps, and the patches to draw. */
        FGBufferHandle mLodRecords{};
        FGBufferHandle mNodeBounds{};
        FGBufferHandle mLodNodes[2]{};
        FGBufferHandle mLodCounters{};
        FGBufferHandle mPatches{};
        FGBufferHandle mPatchArguments{};

        // The ground in the suns' cascades: every patch, seen or not, then those of each cascade.
        FGBufferHandle mAllPatches{};
        FGBufferHandle mShadowCascades{};
        FGBufferHandle mShadowPatches{};
        FGBufferHandle mShadowArguments{};

        FGPipelineHandle mNodeBoundsPipeline{};
        FGPipelineHandle mLodSelectPipeline{};
        FGPipelineHandle mLodArgumentsPipeline{};

        FGBufferHandle mHeightBounds{};
        FGBufferHandle mBoundsScratch{};

        // Noise.
        FGTextureHandle mNoiseTarget{};
        FGBufferHandle mNoiseReadback{};
        FGPipelineHandle mNoisePipeline{};
        FGBufferHandle mNoiseParameters{};

        // Surface colours and layers.
        FGBufferHandle mElevationColors{};
        FGBufferHandle mSurfaces{};
        FGBufferHandle mPaintWeights{};
        FGSamplerHandle mLayerSampler{};

        FGPipelineHandle mTerrainDepthPipeline{};
    };

    /** Draws terrains with as much detail as a view needs. */
    class TerrainModule final : public IActorDrawer {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Terrain" };

        struct Terrain;

        /** A terrain on the graphics card. */
        struct Terrain {
            entt::entity mEntity{ entt::null };
            core::RevisionTracked::Revision mRevision{};
            WorldDescription mWorld{};

            /** The landscape's heights and what they are on its grid: the same map when it fits. */
            asset::HeightmapHandle mSource{};
            asset::HeightmapHandle mHeights{};
            TerrainHoleMapHandle mHoles{};

            /** Where they start in the shared buffers, in bytes. */
            core::usize mHeightOffset{};
            core::usize mHoleOffset{};

            /**
             * Quadtree layout: leaf patches per axis, levels, first node of each level in
             * the shared bounds buffer, and this landscape's slots in the patch list.
             */
            core::uint2 mLeaves{};
            core::u32 mLevels{};
            eastl::array<core::u32, 12> mBoundsOffsets{};
            core::u32 mPatchOffset{};
            core::u32 mPatchCapacity{};
        };

        explicit TerrainModule( rhi::RenderResolution resolution );

        auto SetScene( const scene::World *scene ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;

        auto RegisterTerrainGeneration( FrameGraph &graph ) -> void;

        /** Per-view quadtree LOD walk (FC5). Register after the camera and before any terrain draw. */
        auto RegisterTerrainLod( FrameGraph &graph ) -> void;

        /**
         * Opaque terrain depth (and visibility IDs) before Hi-Z, grass and contact rays.
         * @param virtualTexture Some landscape bakes its layers ( TerrainVirtualTexture ).
         * @param isDeferred     The ground goes into the packed surface ( RegisterSurface ).
         */
        auto RegisterTerrainDepth( FrameGraph &graph, bool virtualTexture, bool isDeferred ) -> void;

        /** The ground casts into the suns' cascades. After meshes, whose depth it is drawn into. */
        auto RegisterTerrainShadows( FrameGraph &graph ) -> void;

        /** The ground's material into the packed surface, once the meshes' is there. */
        auto RegisterSurface( FrameGraph &graph ) -> void;

        /** What grass and water read, and in the Forward path the ground itself, lit while it is drawn. */
        auto RegisterTerrainRendering( FrameGraph &graph, bool hdr = true ) -> void;
        auto RegisterWaterRefraction( FrameGraph &graph, const WaterRefractionLayer &layer, core::u32 index ) -> void;

        MKT_NODISCARD auto CanDrawActors( FrameGraph &graph ) const -> bool override;
        auto SetActorShaders( FGPipelineDescription &pipeline ) const -> void override;
        auto DeclareActorReads( FrameGraph &graph, FGTask &task ) const -> void override;
        auto DrawActors( RasterContext &context, core::Blackboard &blackboard, const ActorMask &mask ) const -> void override;

        /** Landscapes this view draws, filtered once per frame by the terrain upload task. */
        MKT_NODISCARD auto GetTerrains() const -> const eastl::vector<Terrain> &;
        /** Counts grid generations: it changes whenever some terrain's heights do. */
        MKT_NODISCARD auto GetGeometryRevision() const -> core::u64;

        /** Bytes per landscape in Terrain_Surfaces (TerrainSurfaceData). */
        MKT_NODISCARD static auto GetSurfaceRecordSize() -> core::usize;

    private:
        // [Internal types]
        // Rows of one terrain's heights to upload, when only they changed.
        struct HeightEdit {
            core::u32 mTerrain{};
            asset::HeightmapRegion mRegion{};
        };

        struct LayerRequest {
            asset::AssetID mID{};
            asset::TextureKind mKind{};
            asset::AssetHandle<asset::Texture> mHandle{};
            bool mIsUsed{};
        };

    private:
        // [Internal usage]
        MKT_NODISCARD auto HasTerrain() const -> bool;
        MKT_NODISCARD auto CastsShadows() const -> bool;

        auto FilterTerrains() -> void;
        auto DeclareGroundReads( FrameGraph &graph, FGTask &task ) const -> void;
        auto DrawGround( RasterContext &ctx, core::Blackboard &b, const WaterRefractionLayer &layer ) const -> void;
        auto RegisterTerrainDrawPass( FrameGraph &graph, FGTextureHandle color, bool hdr,
            const WaterRefractionLayer &layer = {}, core::u32 index = 0 ) -> void;

        /** Every landscape for the depth pass, or those @p mask names with their numbers. */
        auto DrawPatches( RasterContext &ctx, core::Blackboard &b, const ActorMask *mask ) const -> void;

        auto RegisterNodeBounds( FrameGraph &graph ) -> void;
        auto RegisterHeightBounds( FrameGraph &graph ) -> void;
        auto RegisterNoiseGeneration( FrameGraph &graph ) -> void;
        auto PrepareLod( TransferContext &context, core::Blackboard &blackboard ) -> void;

        auto PrepareGrids( TransferContext &context, core::Blackboard &blackboard ) -> void;

        /** Queues the heights and holes that changed. */
        auto UploadGround( const TerrainModuleInfo &info ) -> void;
        auto UploadSurfaces( TransferContext &context, core::Blackboard &blackboard, bool hdr ) -> void;

    private:
        const scene::World *mScene{};
        MaterialGraphPayload mGraphPayload{};
        const scene::Camera *mCamera{};

        BufferUploadBatch mUploads{};

        eastl::vector<Terrain> mTerrains{};
        eastl::vector<core::uint2> mShadowCascades{}; /**< this frame's: shadow record and face */

        // Present while the view's graph has a terrain virtual texture.
        eastl::unique_ptr<TerrainVirtualTexture> mVirtualTexture{};
        bool mIsDeferred{};

        eastl::vector<LayerRequest> mLayerRequests{};
        eastl::vector<TerrainPaintMapHandle> mPaintSources{};

        // The landscape owns the request and a
        // queued callback keeps it alive through readback.
        eastl::weak_ptr<TerrainNoiseGeneration> mPendingNoise{};

        bool mBudgetWarning{};

        // Noise.
        bool mNoiseSubmitted{};
        bool mNoiseReadbackComplete{};

        // What has to be rebuilt.
        bool mColorsDirty{ true };
        bool mGeometryDirty{ true };// every terrain's heights go up again
        eastl::vector<HeightEdit> mHeightEdits{};
        core::u64 mGeometryRevision{};
        bool mBoundsDirty{ true };
        bool mNodeBoundsDirty{ true };

        // Level of detail.
        core::u32 mNodeBoundsCount{};
        core::u32 mPatchCount{};
        core::u32 mLodLevels{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };

}// namespace mikoto::renderer

#endif//MIKOTO_RENDERER_FORWARD_RENDERER_TERRAIN_MODULE_HH
