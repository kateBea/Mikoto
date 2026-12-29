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

#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_ATMOSPHERE_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_ATMOSPHERE_MODULE_HH

#include <EASTL/optional.h>
#include <EASTL/string_view.h>

#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {
    class FrameGraph;
    enum class CompatibilityAtmosphereStage : core::u32;
    struct CompatibilityTargets;

    /** The atmosphere's sky, drawn as a panorama only when the air or the sun changes
     * ( on-wake passes ). The haze between the camera and the scene is left out.
     */
    class CompatibilityAtmosphereModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Atmosphere" };

        static constexpr eastl::string_view kTransmittancePass{ "Compatibility.AtmosphereTransmittance" };
        static constexpr eastl::string_view kScatteringPass{ "Compatibility.AtmosphereScattering" };
        static constexpr eastl::string_view kSkyPass{ "Compatibility.AtmosphereSky" };

        /** Creates the lookup tables and the panorama; the graph must hold the fallback texture. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

        /** Reads the world's atmosphere and sun and wakes the passes whose inputs changed. */
        auto Prepare( FrameGraph &graph, const scene::World *world ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool { return mEnabled; }

        /** Counts the panorama's changes; zero without an atmosphere. */
        MKT_NODISCARD auto GetRevision() const -> core::u64 { return mEnabled ? mRevision : 0; }

        /** The directional light whose rays cross the air ( World::FindSunLight ). */
        MKT_NODISCARD auto GetSunLight() const -> const eastl::optional<core::u32> & { return mSunLight; }
        /** The part of that light that reaches the ground, per channel. */
        MKT_NODISCARD auto GetSunTransmittance() const -> const core::float3 & { return mSunTransmittance; }

        /** Direction toward the sun, angular radius in radians. */
        MKT_NODISCARD auto GetSun() const -> const core::float4 & { return mData.mSunDirection; }
        /** Radiance of the sun's disk seen from the ground. */
        MKT_NODISCARD auto GetSunRadiance() const -> core::float3;

    private:
        // [Internal usage]
        auto RegisterPass( FrameGraph &graph, const CompatibilityTargets &targets, eastl::string_view name, FGTextureHandle output,
            CompatibilityAtmosphereStage stage ) -> void;

    private:
        AtmosphereSettings mSettings{};
        AtmosphereData mData{};
        eastl::optional<core::u32> mSunLight{};
        core::float3 mSunTransmittance{ 1.0f };

        core::u64 mRevision{};
        bool mEnabled{};
        bool mReady{};// The graph's tables hold mSettings and mData.

        FGPipelineHandle mPipeline{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_ATMOSPHERE_MODULE_HH
