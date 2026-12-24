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

#ifndef MIKOTO_RENDERER_CORE_LIGHT_UNITS_HH
#define MIKOTO_RENDERER_CORE_LIGHT_UNITS_HH

#include <numbers>

#include <Core/Core.hh>
#include <Core/Types.hh>

/**
 * Photometric units of Mikoto's lights, and how they reach the shaders.
 *
 * | Light             | Quantity            | Unit                | For reference                                    |
 * |-------------------|---------------------|---------------------|--------------------------------------------------|
 * | Directional       | illuminance E       | lux ( lx = lm/m² )  | clear noon sun 100,000; overcast 1,000; dusk 10  |
 * | Point             | luminous power Φ    | lumen ( lm )        | candle 12; 60 W bulb 800; street lamp 10,000     |
 * | Spot              | luminous power Φ    | lumen ( lm )        | flashlight 300; headlight 1,500; stage 20,000    |
 * | Area              | luminance L         | nit ( cd/m² )       | monitor 250; light panel 5,000; frosted bulb 1e5 |
 * | Atmosphere sun    | illuminance E       | lux                 | used only when no directional light is the sun   |
 *
 * Values that stay multipliers have a fixed meaning in these units:
 * - Sky light and environment intensity 1 shows an HDR value of 1 at 1 / kPhotometricScale nits ( 10,000 ).
 * - An emissive material's factor × strength of 1 emits 1 / kPhotometricScale nits ( 10,000 ).
 *
 * The shaders work in pre-exposed units. Every photometric amount is multiplied by kPhotometricScale
 * on the CPU, so a 100,000 lx sun reaches them as 10: Frostbite's pre-exposure, held at a fixed value.
 * That keeps daylight inside FP16 render targets ( at most 65504 ). Exposure divides it back out
 * ( Exposure_Helpers.slang ): metering reads nits and real EV100, and a physical camera's exposure H
 * reaches the tone mapper as H / kPhotometricScale, so the units are physical end to end and exposure
 * is the only scale. A per-frame pre-exposure ( the previous frame's exposure ) would keep very dark
 * scenes ( moonlight, 0.1 lx ) precise as well; it would have to reach every shader that reads a light,
 * an emission or the sky, so the scale stays fixed for now.
 *
 * In the shaders ( LightInfo.mIntensity, PunctualLighting_Helpers.slang ):
 * - directional: scaled illuminance, E = color × mIntensity × cos θ
 * - point: scaled luminous intensity I = Φ / 4π ( candela ), E = color × I × window / d² × cos θ
 * - spot: the lumens spread over the cone's solid angle Ω = 2π( 1 − cos θ_outer ), I = Φ / Ω, as in
 *   Unreal; a narrower cone is brighter. A 90° cone ( a hemisphere ) is as bright as a point light
 *   with twice the lumens.
 * - area: scaled luminance, E = color × mIntensity × the shape's form factor
 */
namespace mikoto::renderer {

    /** Photometric amount to shader units: the fixed pre-exposure. */
    inline constexpr core::f32 kPhotometricScale{ 1.0e-4f };

    /** Steradians of a whole sphere: a point light's luminous intensity is I = Φ / 4π. */
    inline constexpr core::f32 kSphereSolidAngle{ 4.0f * std::numbers::pi_v<core::f32> };

    /** Defaults for new lights: a clear sun, a 60 W bulb and a bright light panel. */
    inline constexpr core::f32 kDefaultSunIlluminance{ 100000.0f };
    inline constexpr core::f32 kDefaultLuminousPower{ 800.0f };
    inline constexpr core::f32 kDefaultAreaLuminance{ 10000.0f };

    /** Editor and API limits: beyond the brightest natural sun, a stadium floodlight, a bare filament. */
    inline constexpr core::f32 kMaxIlluminance{ 200000.0f };
    inline constexpr core::f32 kMaxLuminousPower{ 10000000.0f };
    inline constexpr core::f32 kMaxLuminance{ 10000000.0f };

    /** From lux to the units shaders calculate in. */
    MKT_NODISCARD constexpr auto IlluminanceToShader( const core::f32 lux ) -> core::f32 {
        return lux * kPhotometricScale;
    }

    /** From the lumens of a point light to the units shaders calculate in. */
    MKT_NODISCARD constexpr auto LuminousPowerToShaderIntensity( const core::f32 lumens ) -> core::f32 {
        return lumens / kSphereSolidAngle * kPhotometricScale;
    }

    /** A cone narrower than 1° counts as 1°, so a closed spot stays finite. */
    inline constexpr core::f32 kMaximumSpotCosine{ 0.9998477f };

    /** Steradians of a cone with half-angle θ: Ω = 2π( 1 − cos θ ). */
    MKT_NODISCARD constexpr auto GetConeSolidAngle( const core::f32 cosineHalfAngle ) -> core::f32 {
        const core::f32 cosine{ cosineHalfAngle < kMaximumSpotCosine ? cosineHalfAngle : kMaximumSpotCosine };
        return 2.0f * std::numbers::pi_v<core::f32> * ( 1.0f - cosine );
    }

    /** From the lumens of a spot light. They spread over its cone, so a narrow one is brighter. */
    MKT_NODISCARD constexpr auto SpotLuminousPowerToShaderIntensity( const core::f32 lumens, const core::f32 cosineOuterAngle ) -> core::f32 {
        return lumens / GetConeSolidAngle( cosineOuterAngle ) * kPhotometricScale;
    }

    /** From nits to the units shaders calculate in. */
    MKT_NODISCARD constexpr auto LuminanceToShader( const core::f32 nits ) -> core::f32 {
        return nits * kPhotometricScale;
    }

    /** The luminance that shows as the given shader value: an emissive surface of radiance 1 is 1 / kPhotometricScale nits. */
    MKT_NODISCARD constexpr auto ShaderToLuminance( const core::f32 value ) -> core::f32 {
        return value / kPhotometricScale;
    }

    /** glTF ( KHR_lights_punctual ): point and spot intensities are candela. */
    MKT_NODISCARD constexpr auto CandelaToLuminousPower( const core::f32 candela ) -> core::f32 {
        return candela * kSphereSolidAngle;
    }

    MKT_NODISCARD constexpr auto CandelaToSpotLuminousPower( const core::f32 candela, const core::f32 cosineOuterAngle ) -> core::f32 {
        return candela * GetConeSolidAngle( cosineOuterAngle );
    }
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_LIGHT_UNITS_HH
