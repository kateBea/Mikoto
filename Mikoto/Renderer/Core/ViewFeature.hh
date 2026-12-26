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

#ifndef MIKOTO_RENDERER_CORE_VIEW_FEATURE_HH
#define MIKOTO_RENDERER_CORE_VIEW_FEATURE_HH

#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Types.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {
    class FrameGraph;

    /** Where in a view's frame graph a feature adds passes, in the forward pipeline's order. */
    enum class ViewFeatureStage : core::u8 {
        eSimulation,              /**< after the shadow maps, before the scene is shaded */
        eTransparencyGrid,        /**< the order-independent transparency grid's occupancy and splat stages */
        eRender,                  /**< after the scene's own transparency, before tone mapping */
        eAfterTransparencyResolve, /**< order-independent transparency: after its resolve */
        eAfterDepthOfField,       /**< raster views: over the depth of field's result ( DepthOfFieldModuleInfo ) */
    };

    /**
     * A renderer feature that lives in another module ( particles ): its part of one view. The
     * renderer makes one per view from the factories in ViewFeatureRegistry and calls these in
     * its frame, so it never names the feature.
     */
    class IViewFeature {
    public:
        /** Before the view prepares: the feature's work in the world's own graph. */
        virtual auto PrepareWorldGraph() -> void {}

        /** After the world graph prepared, before the view's resources are. */
        virtual auto PrepareFrame( FrameGraph & /*graph*/ ) -> void {}

        virtual auto SetScene( const scene::World * /*scene*/ ) -> void {}
        virtual auto SetCamera( const scene::Camera * /*camera*/ ) -> void {}
        /** How bright the sky lights things, 0 without its light. */
        virtual auto SetEnvironmentScale( core::f32 /*scale*/ ) -> void {}

        /** Adds the feature's passes at @p stage; @p transparencyStage is the grid's
         * kTransparencyStage* for ViewFeatureStage::eTransparencyGrid. */
        virtual auto RegisterPasses( FrameGraph &graph, ViewFeatureStage stage, core::u32 transparencyStage ) -> void = 0;

        /** The passes that draw surfaces, which the armature-only view hides. */
        MKT_NODISCARD virtual auto GetSurfacePasses() const -> eastl::span<const core::cstr> { return {}; }

        virtual ~IViewFeature() = default;
    };

    using ViewFeatureFactory = eastl::function<eastl::unique_ptr<IViewFeature>( rhi::RenderResolution resolution )>;

    /** The view features modules register at startup, by name, in registration order. */
    class ViewFeatureRegistry final {
    public:
        static auto Unregister( eastl::string_view name ) -> void;

        /** Adds a feature to every view made from now on. */
        static auto Register( eastl::string_view name, ViewFeatureFactory factory ) -> void;

        /** One of every registered feature, for a new view. */
        MKT_NODISCARD static auto Create( rhi::RenderResolution resolution ) -> eastl::vector<eastl::unique_ptr<IViewFeature>>;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_VIEW_FEATURE_HH
