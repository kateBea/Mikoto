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
#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_FRAME_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_FRAME_MODULE_HH

#include <EASTL/array.h>

#include <Core/Types.hh>

#include <Renderer/ProbeVolumes/ProbeVolumeBake.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {
    class CompatibilityAtmosphereModule;

    /** Matches CompatibilityFrame.slang. */
    enum class CompatibilityLightType : core::u32 {
        eDirectional,
        ePoint,
        eSpot,
    };

    /** A light as the compatibility renderer's shaders read it. */
    struct CompatibilityLight {
        core::float4 mPositionType{}; /**< Position, CompatibilityLightType in W. */
        core::float4 mDirectionRadius{};
        core::float4 mRadiance{};
        core::float4 mSpot{}; /**< Inner and outer cut-off. */
    };

    /** Fog as the compatibility renderer's shaders read it: even, or thinner with height. */
    struct CompatibilityFog {
        core::float4x4 mWorldToLocal{ 1.0f }; /**< a box of side one, or the sphere in it */
        core::float4 mExtinction{}; /**< Per metre; CompatibilityFogShape in W. */
        core::float4 mScattering{}; /**< Per metre; the phase function's anisotropy in W. */
        core::float4 mHeight{}; /**< Falloff per metre ( 0: even ), the height where density is one, and how far the fog reaches. */
    };

    enum class CompatibilityFogShape : core::u32 {
        eEverywhere,
        eBox,
        eSphere,
    };

    inline constexpr core::usize kCompatibilityMaxFogs{ 4 };
    inline constexpr core::usize kCompatibilityMaxLights{ 32 };
    inline constexpr core::usize kCompatibilityShadowCascades{ 4 };

    using CompatibilityShadowMatrices = eastl::array<core::float4x4, kCompatibilityShadowCascades>;

    /** The frame constant buffer ( CompatibilityFrame.slang, slot kCompatibilityFrameSlot ). */
    struct alignas( 16 ) CompatibilityFrameConstants {
        // The view.
        core::float4x4 mViewProjection{ 1.0f };
        core::float4x4 mInverseSkyViewProjection{ 1.0f };
        core::float4 mCameraPosition{};

        core::float4 mEnvironment{}; /**< Strength, sky blur, last source mip, source kind. */

        // Lights and the shadow of one of them.
        core::uint4 mLighting{}; /**< Light count, 1-based shadow-casting light ( 0: none ), fog count. */
        eastl::array<CompatibilityLight, kCompatibilityMaxLights> mLights{};
        CompatibilityShadowMatrices mShadowViewProjections{}; /**< Nearest first, tiles of one 2x2 map. */

        // The atmosphere's sun.
        core::float4 mSun{}; /**< Direction toward it, angular radius in W. */
        core::float4 mSunRadiance{}; /**< Of its disk. */

        ProbeVolumeShape mProbes{}; /**< Baked light where the camera is; without bricks there is none. */
        eastl::array<CompatibilityFog, kCompatibilityMaxFogs> mFogs{};
    };

    /** Gathers the camera, the active scene lights and fog into the frame constants. */
    class CompatibilityFrameModule {
    public:
        auto Prepare( const scene::World *scene, const scene::Camera *camera, const core::float4 &environment,
            const CompatibilityAtmosphereModule &atmosphere, const CompatibilityShadowMatrices &shadowMatrices, core::u32 shadowLight, const ProbeVolumeShape &probes ) -> void;

        MKT_NODISCARD auto GetConstants() const -> const CompatibilityFrameConstants & { return mConstants; }

    private:
        // [Internal usage]
        auto GatherLights( const scene::World &scene, const CompatibilityAtmosphereModule &atmosphere ) -> void;
        auto GatherFogs( const scene::World &scene ) -> void;

    private:
        CompatibilityFrameConstants mConstants{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_FRAME_MODULE_HH
