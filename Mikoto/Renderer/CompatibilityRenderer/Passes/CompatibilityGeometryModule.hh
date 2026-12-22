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
#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_GEOMETRY_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_GEOMETRY_MODULE_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Core/MeshRenderData.hh>

namespace mikoto::material {
    class SurfaceMaterial;
}

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {
    class FGTask;
    class FrameGraph;
    class RasterContext;
    class CompatibilityEnvironmentModule;
    class CompatibilityMeshArena;
    class OutlineSet;
    struct CompatibilityFrameConstants;
    struct CompatibilityTargets;

    /** Visible meshes with conventional vertex input and fixed material slots. The scene,
     * selection and shadow passes draw the same lists with their own pipelines.
     */
    class CompatibilityGeometryModule {
    public:
        /** Creates the mesh pipelines in the graph; draws read their meshes from @p meshes. */
        auto Register( FrameGraph &graph, const CompatibilityMeshArena &meshes ) -> void;

        /** Gathers this frame's opaque and blended draws and marks their meshes in the arena.
         * @param hoverID is outlined with @p selection.
         */
        auto Prepare( const scene::World &scene, const scene::Camera &camera, core::u32 hoverID, const OutlineSet &selection,
            const OutlineSet &outlines, CompatibilityMeshArena &meshes ) -> void;

        /** Declares the arena buffers a pass that draws meshes reads. */
        auto DeclareMeshReads( FGTask &task ) const -> void;
        auto Clear() -> void;

        /** Opaque, then blended draws over their depth-writing pre-pass, sorted back to front. */
        auto DrawScene( RasterContext &context, const CompatibilityTargets &targets, const CompatibilityEnvironmentModule &environment,
            const CompatibilityFrameConstants &frame, bool shadowed ) const -> void;
        auto DrawSelection( RasterContext &context, const CompatibilityTargets &targets, const CompatibilityEnvironmentModule &environment,
            const CompatibilityFrameConstants &frame ) const -> void;
        auto DrawShadows( RasterContext &context, const CompatibilityTargets &targets, const CompatibilityEnvironmentModule &environment,
            const CompatibilityFrameConstants &frame ) const -> void;

        MKT_NODISCARD auto HasOutlines() const -> bool { return mHasOutlines; }
        MKT_NODISCARD auto GetDrawCount() const -> core::usize { return mOpaque.size() + mTransparent.size(); }

    private:
        // [Internal types]
        struct Draw {
            MeshRenderDataHandle mMesh{};
            const material::SurfaceMaterial *mSurface{};

            core::float4x4 mWorld{ 1.0f };
            core::float4x4 mNormalMatrix{ 1.0f };

            core::u32 mID{};
            core::f32 mDepth{};// View-space depth of the mesh's sort center.
            core::u32 mOutline{};// PackCompatibilityOutline
        };

    private:
        // [Internal usage]

        // Binds a pipeline with the slots every draw of the pass shares.
        auto BeginPipeline( RasterContext &context, FGPipelineHandle pipeline, const CompatibilityTargets &targets,
            const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame, FGTextureHandle shadowMap ) const -> void;
        auto DrawList( RasterContext &context, eastl::span<const Draw> draws, const CompatibilityTargets &targets, bool blendPass ) const -> void;
        auto DrawEverything( RasterContext &context, FGPipelineHandle pipeline, const CompatibilityTargets &targets,
            const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame ) const -> void;

    private:
        const CompatibilityMeshArena *mMeshes{};
        FGPipelineHandle mOpaquePipeline{};
        FGPipelineHandle mBlendPipeline{};
        FGPipelineHandle mSelectionPipeline{};
        FGPipelineHandle mShadowPipeline{};

        eastl::vector<Draw> mOpaque{};
        eastl::vector<Draw> mTransparent{};// Sorted back to front.
        bool mHasOutlines{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_GEOMETRY_MODULE_HH
