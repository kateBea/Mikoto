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
#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_ENVIRONMENT_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_ENVIRONMENT_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/string_view.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::material {
    class SkyboxMaterial;
}

namespace mikoto::renderer {
    class FGTask;
    class FrameGraph;
    class RasterContext;
    class ShaderContext;
    struct CompatibilityFrameConstants;
    struct CompatibilityTargets;

    /** The sky this frame: a panorama or six faces, read straight from the skybox material. */
    struct CompatibilityEnvironment {
        static constexpr core::usize kSourceCount{ 7 };// Panorama, then the six faces.

        eastl::array<rhi::TextureHandle, kSourceCount> mSources{};
        core::float4 mParameters{};// Strength, sky blur, last source mip, source kind ( CompatibilityFrame.slang ).
        bool mHasSkybox{};
        bool mLit{};// The filtered lighting atlas holds this sky.
    };

    /** The skybox, its image-based lighting atlas and the BRDF table. The atlas is baked
     * only when the sky changes ( an on-wake pass ).
     */
    class CompatibilityEnvironmentModule {
    public:
        static constexpr eastl::string_view kBakePass{ "Compatibility.EnvironmentBake" };

        /** Creates the environment targets in the graph and registers the bake passes. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

        /** Resolves this frame's sky and wakes the bake when it changed. */
        auto Prepare( FrameGraph &graph, const material::SkyboxMaterial *skybox, core::f32 strength, core::f32 blur ) -> void;

        MKT_NODISCARD auto GetEnvironment() const -> const CompatibilityEnvironment & { return mEnvironment; }

        /** Fixed slots of the sky sources ( CompatibilityEnvironment.slang ) and of the lighting atlas and BRDF table. */
        static auto AddSourceBindings( FGPipelineDescription &pipeline ) -> void;
        static auto AddLightingBindings( FGPipelineDescription &pipeline ) -> void;

        /** Declares the graph textures the bindings below may read. */
        static auto DeclareReads( FGTask &task, const CompatibilityTargets &targets ) -> void;

        auto BindSources( ShaderContext &context, const CompatibilityTargets &targets ) const -> void;
        auto BindLighting( ShaderContext &context, const CompatibilityTargets &targets ) const -> void;

        /** Draws the sky behind the scene, inside the scene pass. */
        auto DrawSkybox( RasterContext &context, const CompatibilityTargets &targets, const CompatibilityFrameConstants &frame ) const -> void;

    private:
        CompatibilityEnvironment mEnvironment{};
        eastl::array<rhi::TextureHandle, CompatibilityEnvironment::kSourceCount> mBakedSources{};
        bool mBaked{};

        FGPipelineHandle mSkyboxPipeline{};
        FGPipelineHandle mBakePipeline{};
        FGPipelineHandle mBrdfPipeline{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_ENVIRONMENT_MODULE_HH
