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
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityAtmosphereModule.hh>
#include <Renderer/ProbeVolumes/ProbeVolumeScene.hh>

namespace mikoto::material {
    class SkyboxMaterial;
}

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {
    class FGTask;
    class FrameGraph;
    class RasterContext;
    class ShaderContext;
    struct CompatibilityFrameConstants;
    struct CompatibilityTargets;

    /** The sky this frame: the atmosphere, or a panorama or six faces read straight from the skybox material. */
    struct CompatibilityEnvironment {
        static constexpr core::usize kSourceCount{ 7 }; /**< Panorama, then the six faces. */

        eastl::array<rhi::TextureHandle, kSourceCount> mSources{};
        core::float4 mParameters{}; /**< Strength, sky blur, last source mip, source kind ( CompatibilityFrame.slang ). */
        bool mHasSky{};
        bool mIsAtmosphere{}; /**< The panorama is the atmosphere's. */
        bool mLit{}; /**< The filtered lighting atlas holds this sky. */
    };

    /** The sky, its image-based lighting atlas and the BRDF table. The atlas is baked
     * only when the sky changes ( an on-wake pass ).
     */
    class CompatibilityEnvironmentModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Sky light" };

        static constexpr eastl::string_view kBakePass{ "Compatibility.EnvironmentBake" };

        /** Creates the environment targets in the graph and registers the bake passes. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

        /** Resolves this frame's sky and wakes the bake when it changed. The world's atmosphere, when it
         * lights the scene, goes before @p skybox.
         */
        auto Prepare( FrameGraph &graph, const scene::World *world, const material::SkyboxMaterial *skybox, core::f32 strength, core::f32 blur ) -> void;

        auto BindSources( ShaderContext &context, const CompatibilityTargets &targets ) const -> void;
        auto BindLighting( ShaderContext &context, const CompatibilityTargets &targets ) const -> void;

        MKT_NODISCARD auto GetAtmosphere() const -> const CompatibilityAtmosphereModule & { return mAtmosphere; }

        /** Draws the sky behind the scene, inside the scene pass. */
        auto DrawSkybox( RasterContext &context, const CompatibilityTargets &targets, const CompatibilityFrameConstants &frame ) const -> void;

        MKT_NODISCARD auto GetEnvironment() const -> const CompatibilityEnvironment & { return mEnvironment; }

        /** The baked light the camera stands in, or nearest to it: one volume is all these pipelines have room for. */
        auto PrepareProbes( const scene::World *world, const core::float3 &eye, bool isEnabled ) -> void;
        MKT_NODISCARD auto GetProbes() const -> const ProbeVolumeShape & { return mProbes.mShape; }

        /** Fixed slots of the sky sources ( CompatibilityEnvironment.slang ) and of the lighting atlas and BRDF table. */
        static auto AddSourceBindings( FGPipelineDescription &pipeline ) -> void;
        static auto AddLightingBindings( FGPipelineDescription &pipeline ) -> void;

        /** Declares the graph textures the bindings below may read. */
        static auto DeclareReads( FGTask &task, const CompatibilityTargets &targets ) -> void;

    private:
        CompatibilityEnvironment mEnvironment{};
        CompatibilityAtmosphereModule mAtmosphere{};
        eastl::array<rhi::TextureHandle, CompatibilityEnvironment::kSourceCount> mBakedSources{};
        core::u64 mBakedAtmosphere{};// CompatibilityAtmosphereModule::GetRevision

        PlacedProbeVolume mProbes{};
        rhi::TextureHandle mNoProbes{}; // stands in where there is no volume
        bool mBaked{};

        FGPipelineHandle mSkyboxPipeline{};
        FGPipelineHandle mBakePipeline{};
        FGPipelineHandle mBrdfPipeline{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_ENVIRONMENT_MODULE_HH
