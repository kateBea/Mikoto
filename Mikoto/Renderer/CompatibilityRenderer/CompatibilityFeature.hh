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

#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_FEATURE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_FEATURE_HH

#include <EASTL/functional.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {
    class CompatibilityEnvironmentModule;
    class FGTask;
    class FrameGraph;
    class RasterContext;
    struct CompatibilityFrameConstants;
    struct CompatibilityTargets;

    /** What the scene pass has bound for everyone who draws in it. */
    struct CompatibilitySceneInputs {
        const CompatibilityTargets &mTargets;
        const CompatibilityEnvironmentModule &mEnvironment;
        const CompatibilityFrameConstants &mFrame;
    };

    /** What IViewFeature is for the forward renderer: a part of the compatibility renderer that lives in another module
     * ( particles ). The renderer makes one per view and never names it. */
    class ICompatibilityFeature {
    public:
        /** Creates pipelines and adds the passes that come before the scene. */
        virtual auto Register( FrameGraph &graph ) -> void = 0;

        /** What Draw reads, for the scene pass. */
        virtual auto DeclareReads( FGTask &task ) const -> void = 0;

        /** Gathers the frame. Without a world or a camera there is nothing to draw. */
        virtual auto Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera ) -> void = 0;

        /** After the scene's meshes, blended over them. */
        virtual auto Draw( RasterContext &context, const CompatibilitySceneInputs &scene ) const -> void = 0;

        virtual ~ICompatibilityFeature() = default;
    };

    using CompatibilityFeatureFactory = eastl::function<eastl::unique_ptr<ICompatibilityFeature>()>;

    /** The features modules register at startup, by name, in registration order. */
    class CompatibilityFeatureRegistry final {
    public:
        static auto Unregister( eastl::string_view name ) -> void;

        /** Adds a feature to every view made from now on. */
        static auto Register( eastl::string_view name, CompatibilityFeatureFactory factory ) -> void;

        /** One of every registered feature, for a new view. */
        MKT_NODISCARD static auto Create() -> eastl::vector<eastl::unique_ptr<ICompatibilityFeature>>;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_FEATURE_HH
