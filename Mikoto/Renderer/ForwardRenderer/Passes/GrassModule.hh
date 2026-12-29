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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_GRASS_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_GRASS_MODULE_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    class GrassModule;

    /** The grass's resources in the graph. */
    struct GrassModuleInfo {
        const GrassModule *mModule{};

        // The picture's depth with blades in front, and where they are, for contact shadows.
        FGTextureHandle mGrassContactDepth{};
        FGTextureHandle mGrassContactMask{};
        FGPipelineHandle mGrassContactDepthPipeline{};
        FGPipelineHandle mGrassContactMeshDepthPipeline{};

        FGPipelineHandle mGrassShadowPipeline{};

        /**
         * Blades: the tiles on the terrain's patches, how many there are, the size of the dispatches
         * that fill them, and their draws.
         */
        FGBufferHandle mGrassDescriptions{};
        FGBufferHandle mGrassTiles{};
        FGBufferHandle mGrassCounters{};
        FGBufferHandle mGrassDispatches{};
        FGBufferHandle mGrassBlades{};
        FGBufferHandle mGrassArguments{};
        FGBufferHandle mGrassMeshes{};

        FGBufferHandle mGrassHiZ{};

        FGPipelineHandle mGrassDepthPipeline{};
        FGPipelineHandle mGrassTilesPipeline{};
        FGPipelineHandle mGrassArgumentsPipeline{};
        FGPipelineHandle mGrassGeneratePipeline{};
        FGPipelineHandle mGrassRenderPipeline{};
        FGPipelineHandle mGrassMeshPipeline{};

        /** Terrain inputs, named by the grass preparation from TerrainModuleInfo. */
        FGBufferHandle mTerrainGrids{};
        FGBufferHandle mTerrainHeights{};
        FGBufferHandle mTerrainHoles{};
        FGBufferHandle mTerrainSurfaces{};
        FGBufferHandle mTerrainPaintWeights{};
    };

    /** Procedural grass on the terrain grid (Ghost of Tsushima: tiles, clumps, 15/7-vertex
     * blades, wind from the world wind field). Split out of the terrain module; it reads the
     * terrain list and the terrain's grid, surfaces and paint weights.
     */
    class GrassModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Grass" };

        /** One terrain's grass; its index is its GrassDescription and its run of draw arguments. */
        struct GrassDraw {
            entt::entity mTerrain{ entt::null };

            /** The most patches its terrain draws. */
            core::u32 mPatchCapacity{};

            // Its range of blades.
            core::u32 mFirstBlade{};
            core::u32 mCapacity{};

            // Settings of the patch.
            bool mCustomMesh{};
            bool mCastShadows{};
            bool mContactShadows{};

            core::u32 mProxyVertices{};
        };

        explicit GrassModule( rhi::RenderResolution resolution );

        auto SetScene( const scene::World *scene ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;
        auto SetTerrain( const TerrainModule *terrain ) -> void;

        auto RegisterGrass( FrameGraph &graph ) -> void;
        /** Whether blades cast short shadows that the picture itself has to show ( SunShadowModule ). */
        MKT_NODISCARD auto HasContactShadows() const -> bool;

        auto RegisterGrassShadows( FrameGraph &graph ) -> void;
        auto RegisterGrassPreparation( FrameGraph &graph ) -> void;

        /** Grass this view generated last, filled once per frame by the grass upload. */
        MKT_NODISCARD auto GetDraws() const -> const eastl::vector<GrassDraw> &;

    private:
        // [Internal types]
        struct GrassMeshVertex {
            core::float4 mPosition{};
            core::float4 mNormal{};
        };

        struct GrassMesh {
            // Assets.
            asset::AssetHandle<asset::Model> mRequest{};
            asset::AssetHandle<asset::Texture> mTexture{};
            rhi::TextureHandle mInlineTexture{};

            // What the vertices were read from.
            const MeshRenderData *mSource{};
            core::RevisionTracked::Revision mRevision{};
            core::u32 mMeshIndex{};

            eastl::vector<GrassMeshVertex> mVertices{};
        };

    private:
        // [Internal usage]
        /** Whether some landscape grows grass; what this view draws of it is only known after the upload. */
        MKT_NODISCARD auto HasGrass() const -> bool;

        auto UploadGrass( TransferContext &context, core::Blackboard &blackboard ) -> void;

        /** The tiles on the patches the terrain draws, then the sizes of the dispatches that fill them. */
        auto RegisterTiles( FrameGraph &graph ) -> void;

    private:
        const scene::World *mScene{};
        const scene::Camera *mCamera{};
        const TerrainModule *mTerrain{};
        eastl::vector<GrassDraw> mGrassDraws{};
        eastl::vector<GrassMesh> mGrassMeshes{};
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_GRASS_MODULE_HH
