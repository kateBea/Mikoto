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
#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_SHADOW_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_SHADOW_MODULE_HH

#include <EASTL/string_view.h>

#include <Core/Types.hh>

#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityFrameModule.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {
    class FrameGraph;
    class CompatibilityEnvironmentModule;
    class CompatibilityGeometryModule;
    struct CompatibilityTargets;
    struct SceneRenderSettings;

    /** One directional shadow in cascades fitted to the camera, from the first shadow-casting sun.
     * The cascades are tiles of one map ( CompatibilityPBR_Frag.slang ).
     */
    class CompatibilityShadowModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Shadows" };

        static constexpr eastl::string_view kPass{ "Compatibility.Shadows" };

        /** Creates the shadow targets and registers the shadow pass. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets, const CompatibilityGeometryModule &geometry,
            const CompatibilityEnvironmentModule &environment ) -> void;

        /** Picks this frame's shadow light and fits the map; returns whether there is one. */
        auto Prepare( const scene::World &scene, const scene::Camera &camera, core::usize casters,
            const SceneRenderSettings &settings, core::u32 resolution ) -> bool;
        auto Clear() -> void;

        MKT_NODISCARD auto GetLightIndex() const -> core::u32 { return mLightIndex; }
        MKT_NODISCARD auto GetDiagnostics() const -> const ShadowDiagnostics & { return mDiagnostics; }
        MKT_NODISCARD auto GetMatrices() const -> const CompatibilityShadowMatrices & { return mMatrices; }

        /** Texels per side of one cascade. */
        MKT_NODISCARD static auto GetResolution( ShadowMapQuality quality ) -> core::u32;

    private:
        CompatibilityShadowMatrices mMatrices{};
        core::u32 mLightIndex{};// 1-based index in the frame's lights; 0 without a shadow.
        ShadowDiagnostics mDiagnostics{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_SHADOW_MODULE_HH
