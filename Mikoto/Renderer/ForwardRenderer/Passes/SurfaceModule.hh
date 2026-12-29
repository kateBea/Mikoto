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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_SURFACE_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_SURFACE_MODULE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/SurfaceTiles.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {

    /** The surface the deferred path lights ( base/DeferredSurface.slang ). */
    struct SurfaceModuleInfo {
        FGTextureHandle mSurface{}; /**< 16 bytes a pixel */
        FGBufferHandle mLayers{};   /**< 64 bytes for each pixel with a coat, fuzz and the like */
        FGBufferHandle mLayerCount{}; /**< how many pixels asked for them */
        core::u32 mLayerCapacity{};   /**< how many there is room for this frame */
    };

    /** The pixels with layers of the last frame read back. */
    struct SurfaceStatistics {
        core::u32 mLayeredPixels{};
        core::u32 mLayerCapacity{}; /**< 0 without the deferred path */
    };

    /**
     * Works out each pixel's material from the visibility buffer, once. It leaves the distance, normal
     * and emission that ambient occlusion, reflections, contours and bloom read, and for the deferred
     * path the packed surface. Tiles are sorted first: materials without a graph get a shader that
     * doesn't know graphs.
     */
    class SurfaceModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Materials" };

        explicit SurfaceModule( rhi::RenderResolution resolution );

        /** After every pass that writes the visibility buffer, and the decals. */
        auto RegisterPasses( FrameGraph &graph, bool isDeferred ) -> void;

        /** Once everything that has a surface is in: how many pixels asked for layers. */
        auto RegisterStatistics( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto GetStatistics() const -> const SurfaceStatistics &;

    private:
        // [Internal usage]
        auto RegisterReset( FrameGraph &graph ) -> void;
        auto RegisterStage( FrameGraph &graph, core::cstr name, core::cstr shader, core::u32 list ) -> void;

    private:
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        SurfaceTiles mTiles{};
        FGBufferHandle mLayerCountReadback{};
        SurfaceStatistics mStatistics{};
    };

    /** Whether opaque meshes are lit from the packed surface. */
    MKT_NODISCARD auto IsDeferred( const FrameGraph &graph ) -> bool;

    /** Declares that a drawing pass adds what is no mesh, like the ground, to the surface: the first color targets. */
    auto DrawIntoSurface( FGTask &task, const FrameGraph &graph ) -> void;
    auto AddSurfaceTargets( RenderBeginDescription &description, const core::Blackboard &blackboard ) -> void;
    auto AddSurfaceFormats( FGPipelineDescription &pipeline ) -> void;
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_SURFACE_MODULE_HH
