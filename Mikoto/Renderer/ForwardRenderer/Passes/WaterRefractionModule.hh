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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_WATER_REFRACTION_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_WATER_REFRACTION_MODULE_HH

#include <EASTL/fixed_vector.h>

#include <Core/Types.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>

namespace mikoto::scene {
    class World;
    class Camera;
}

namespace mikoto::renderer {
    /** The captures see this many times the view's width and height ( GetWaterRefractionCamera ). */
    inline constexpr core::f32 kWaterRefractionGuardBand{ 2.0f };

    class GeometryShadingModule;
    class TerrainModule;

    using WaterRefractionPlanes = eastl::fixed_vector<core::float4, 4, true>;

    /** What is behind a water's surface. */
    struct WaterRefractionLayer {
        FGTextureHandle mColor{};
        FGTextureHandle mDepth{};

        FGBufferHandle mPlane{};
        FGBufferHandle mFrame{};

        core::u32 mView{}; /**< view of WaterRefractionInfo::mViews */
        core::u32 mWidth{};
        core::u32 mHeight{};
    };

    /** The pictures behind every water of a view. */
    struct WaterRefractionInfo {
        eastl::vector<WaterRefractionLayer> mLayers{};
        const GeometryViewBatch *mViews{}; /**< one camera-table view per layer, clipped to its water */
        core::u32 mWidth{};
        core::u32 mHeight{};
    };

    /** Per-view underwater backgrounds. Coplanar water surfaces share one layer. */
    class WaterRefractionModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Water" };

        explicit WaterRefractionModule( rhi::RenderResolution resolution );

        auto SetWorld( const scene::World *world ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;
        /** Configures capture resolution before graph registration.
         * @param scale Linear resolution relative to the main view, in [0.25, 1].
         */
        auto SetResolutionScale( core::f32 scale ) -> void;
        /** The largest error of a level of detail, in the capture's pixels; zero draws full meshes. */
        auto SetLodError( core::f32 pixels ) -> void;

        auto RegisterPasses( FrameGraph &graph, GeometryShadingModule &geometry,
            TerrainModule &terrain, core::u32 capacity ) -> void;

        /** Finds the shared capture for a water actor.
         * @param world Water-local to world transform.
         * @return Capture index, or the invalid index when refraction is disabled.
         */
        MKT_NODISCARD auto GetLayerIndex( const core::float4x4 &world ) const -> core::u32;

        /** Collects enabled water planes without allocating GPU resources.
         * @param world Borrowed world; null produces an empty collection.
         * @return Unique normalized planes, retaining first-appearance order.
         */
        MKT_NODISCARD static auto GetPlanes( const scene::World *world ) -> WaterRefractionPlanes;

        /** Gets the mean surface plane from the water actor's transform.
         * @param world Water-local to world transform.
         * @return Normalized world plane, with positive distance above water.
         */
        MKT_NODISCARD static auto GetPlane( const core::float4x4 &world ) -> core::float4;

    private:
        WaterRefractionPlanes mPlanes{};
        GeometryViewBatch mViews{};
        const scene::Camera *mCamera{};
        core::f32 mResolutionScale{ .5f };
        core::f32 mLodError{};
        rhi::RenderResolution mResolution{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_WATER_REFRACTION_MODULE_HH
