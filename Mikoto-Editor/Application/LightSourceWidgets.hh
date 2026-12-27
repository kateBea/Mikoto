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

#ifndef MIKOTO_EDITOR_APPLICATION_LIGHT_SOURCE_WIDGETS_HH
#define MIKOTO_EDITOR_APPLICATION_LIGHT_SOURCE_WIDGETS_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/SkyboxMaterial.hh>

#include <Renderer/Core/Light.hh>

namespace mikoto::editor {

    /** A light's intensity in its own unit, with a button for the brightness of things everybody knows. */
    auto DrawLightIntensity( core::cstr id, renderer::LightType type, renderer::LightObject &light ) -> void;

    /** The same button for a surface that glows. @param nits Changed when one is picked. */
    auto DrawLuminancePresets( core::cstr id, core::f32 &nits ) -> bool;

    /**
     * A color as the temperature of a glowing body, in kelvin.
     * @param color Linear Rec. 709; keeps its brightness.
     */
    auto DrawColorTemperature( core::cstr id, core::float3 &color ) -> bool;

    /** Where a time of day has the sun, and how bright it is there. */
    struct SunPreset {
        core::f32 mElevation{}; /**< Degrees over the horizon. */
        core::f32 mIlluminance{}; /**< Lux, above the air. */
    };

    /** A list of times of day and weathers. @returns The one picked just now. */
    MKT_NODISCARD auto DrawSunPresets( core::cstr id ) -> eastl::optional<SunPreset>;

    /**
     * How much light a sky picture throws on level ground, in lux. The picture is measured once, in the
     * background; until then, and for pictures that can't be read, this is the plain multiplier.
     * Another picture gets the same light.
     */
    auto DrawSkyIlluminance( material::SkyboxMaterial &sky ) -> bool;

    /** The direction to the brightest spot of a sky's picture. Nothing while it is measured, or when it can't be. */
    MKT_NODISCARD auto FindSkySun( const material::SkyboxMaterial &sky ) -> eastl::optional<core::float3>;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_LIGHT_SOURCE_WIDGETS_HH
