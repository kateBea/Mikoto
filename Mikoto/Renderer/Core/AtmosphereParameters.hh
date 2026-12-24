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

#ifndef MIKOTO_RENDERER_CORE_ATMOSPHERE_PARAMETERS_HH
#define MIKOTO_RENDERER_CORE_ATMOSPHERE_PARAMETERS_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/LightUnits.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {
    /** The brightest sun the sky takes, in lux: 1000 in shader units keeps the sky tables inside FP16. */
    inline constexpr core::f32 kMaxSunIlluminance{ 1000.0f / kPhotometricScale };

    /** The sun the atmosphere scatters. */
    struct AtmosphereSun {
        core::float3 mDirection{}; /**< Toward the sun, unit length. */
        core::float3 mIlluminance{}; /**< Above the atmosphere, in shader units ( LightUnits.hh ). */
        eastl::optional<core::u32> mLight{}; /**< GUID of the directional light it comes from. */
    };

    /** The scene's sun light ( World::FindSunLight ), else the settings' own sun. */
    MKT_NODISCARD auto FindAtmosphereSun( const scene::World &world, const AtmosphereSettings &settings ) -> AtmosphereSun;

    /** The shaders' description of the planet, its air and the sun. The view stays empty.
     * @param settings Sanitized settings.
     */
    MKT_NODISCARD auto MakeAtmosphereData( const AtmosphereSettings &settings, const AtmosphereSun &sun ) -> AtmosphereData;

    /** Whether both describe the same planet and air, so the tables that hold for every sun and camera do too. */
    MKT_NODISCARD auto IsSameAtmosphereMedium( const AtmosphereSettings &first, const AtmosphereSettings &second ) -> bool;

    /** The part of the sun's light that reaches the ground, per channel; zero with the sun below the horizon. */
    MKT_NODISCARD auto GetGroundSunTransmittance( const AtmosphereData &data ) -> core::float3;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_ATMOSPHERE_PARAMETERS_HH
