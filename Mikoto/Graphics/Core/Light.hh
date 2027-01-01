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

#ifndef MIKOTO_GRAPHICS_LIGHT_HH
#define MIKOTO_GRAPHICS_LIGHT_HH

#include <cmath>
#include <numbers>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <EASTL/shared_ptr.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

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

/**
 * IES photometric profiles ( ANSI/IES LM-63, the 1986 to 2019 revisions ): how a luminaire's luminous
 * intensity varies with direction. A point or spot light with a profile keeps its lumens; the profile
 * only redistributes them.
 *
 * The file's candela table is resampled onto a fixed grid over the vertical angle θ ( 0 at nadir, the
 * light's down axis, to 180° at zenith ) and the horizontal angle φ ( 0 along the light's x axis,
 * turning towards its z axis, around the full circle ), and normalized so its mean over the sphere is
 * one:
 *
 *   I'( θ, φ ) = I( θ, φ ) × 4π / ∫ I dω,   ∫ I dω = Σ I sin θ Δθ Δφ
 *
 * so multiplying a light's intensity Φ / 4π by I' gives the luminaire's shape at the light's power.
 * Only type C photometry ( the vertical axis is the lamp's, as for almost every architectural fixture )
 * is read. Horizontal symmetries the format allows ( one plane, a quadrant, a half ) are unfolded.
 * https://www.ies.org/standards/standards-under-development/lm-63-19/
 */

namespace mikoto::graphics {

    // =================================================
    // Units
    // =================================================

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

    // =================================================
    // IES profiles
    // =================================================

    /** The resampled grid: φ along the rows ( texture x ), θ down the columns ( texture y ). */
    inline constexpr core::u32 kIesHorizontalSamples{ 64 };
    inline constexpr core::u32 kIesVerticalSamples{ 64 };
    inline constexpr core::u32 kIesSampleCount{ kIesHorizontalSamples * kIesVerticalSamples };

    /** How a lamp spreads its light, read from an IES file. */
    struct IesProfile {
        eastl::vector<core::f32> mValues{}; /**< kIesSampleCount, row by row ( θ ), sphere mean 1 */
    };

    /** @throws RuntimeException When the text is not an LM-63 file with type C photometry. */
    MKT_NODISCARD auto ParseIesProfile( eastl::string_view text ) -> IesProfile;

    /**
     * The profile of a file. Lights with the same file share it for as long as one of them is there.
     * @throws RuntimeException When the file cannot be read or parsed.
     */
    MKT_NODISCARD auto LoadIesProfile( const filesystem::Path &path ) -> eastl::shared_ptr<const IesProfile>;

    // =================================================
    // Lights
    // =================================================

    /** What a light is. */
    enum class LightType {
        eDirectional,
        ePoint,
        eSpot,
        eAreaLight,
        eSkyLight
    };

    /** The unit of a light's intensity: "lx", "lm" or "nit" ( LightUnits.hh ). */
    MKT_NODISCARD auto GetIntensityUnit( LightType type ) -> core::cstr;

    /**
     * Color and intensity shared by every light. The color is linear and unitless; the intensity's
     * unit depends on the light ( LightUnits.hh ): directional lux, point and spot lumens, area nits.
     */
    class LightObject : public core::RevisionTracked {
    public:
        template<typename... Args>
        auto SetColor( Args &&...args ) -> void {
            const core::float3 color{ eastl::forward<Args>( args )... };
            SetColor( color );
        }

        auto SetIntensity( float intensity ) -> void;
        auto SetIsShadowCaster( bool value ) -> void;
        auto SetColor( const core::float3 &color ) -> void;

        /**
         * An IES profile ( IesProfile.hh ) shaping a point or spot light at its own power; an empty path
         * removes it. A file that cannot be read is logged and leaves the light unshaped.
         */
        auto SetIesProfile( const filesystem::Path &path ) -> void;

        MKT_NODISCARD auto GetIntensity() const -> float;
        MKT_NODISCARD auto IsShadowCaster() const -> bool;
        MKT_NODISCARD auto GetColor() const -> const core::float3 &;

        MKT_NODISCARD auto GetIesProfilePath() const -> const filesystem::Path &;
        MKT_NODISCARD auto GetIesProfile() const -> const eastl::shared_ptr<const IesProfile> &;

    protected:
        LightObject() = default;
        explicit LightObject( const float intensity )
            : mIntensity{ intensity } {
        }

        // Invalid and zero-length directions consistently fall back to world down.
        MKT_NODISCARD static auto NormalizeDirection( core::float3 direction ) -> core::float3;

    private:
        core::float3 mColor{ 1.0f, 1.0f, 1.0f };
        float mIntensity{ 1.0f };

        bool mIsShadowCaster{};

        filesystem::Path mIesPath{};
        eastl::shared_ptr<const IesProfile> mIesProfile{};
    };

    /** Intensity: luminous power in lumens. */
    class PointLight : public LightObject {
    public:
        explicit PointLight()
            : LightObject{ kDefaultLuminousPower } {
        }

        auto SetRadius( float radius ) -> void;
        auto SetSourceRadius( float radius ) -> void;

        MKT_NODISCARD auto GetRadius() const -> float;
        MKT_NODISCARD auto GetSourceRadius() const -> float;

        ~PointLight() = default;

    private:
        float mRadius{ 10.0f };     // Where the falloff ends, in metres ( as a spot light's ).
        float mSourceRadius{ 0.1f };// Emitting sphere radius in world units; zero gives a point source.
    };

    /** Intensity: illuminance in lux, on a surface facing the light. */
    class DirectionalLight : public LightObject {
    public:
        explicit DirectionalLight()
            : LightObject{ kDefaultSunIlluminance } {
        }

        auto SetAngularRadius( float degrees ) -> void;
        template<typename... Args>
        auto SetDirection( Args &&...args ) -> void {
            SetNormalizedDirection( core::float3( eastl::forward<Args>( args )... ) );
        }

        MKT_NODISCARD auto GetAngularRadius() const -> float;
        MKT_NODISCARD auto GetDirection() const -> const core::float3 &;

        /** Returns a normalized direction after applying the entity's world transform.
         * @param world Entity-to-world transform, including its parents; translation is ignored.
         * @return Unit world direction, or world down if the transformed direction is invalid.
         */
        MKT_NODISCARD auto GetWorldDirection( const core::float4x4 &world ) const -> core::float3;

        ~DirectionalLight() = default;

    private:
        // [Internal usage]
        auto SetNormalizedDirection( core::float3 direction ) -> void;

    private:
        core::float3 mDirection{ -1.0f, -1.0f, -1.0f };// default pointing diagonally down
        float mAngularRadius{ 0.266f };                // Solar half-angle in degrees; zero retains an ideal distant light.
    };

    /** Intensity: luminous power in lumens, spread over the cone: a narrower cone is brighter. */
    class SpotLight : public LightObject {
    public:
        explicit SpotLight();

        template<typename... Args>
        auto SetDirection( Args &&...args ) -> void {
            SetNormalizedDirection( core::float3( eastl::forward<Args>( args )... ) );
        }

        /** Cone half-angles are degrees in the editor/runtime API; glTF imports radians. */
        auto SetConeAngles( float innerDegrees, float outerDegrees ) -> void;
        auto SetInnerConeAngle( float degrees ) -> void;
        auto SetOuterConeAngle( float degrees ) -> void;

        auto SetRadius( float radius ) -> void;

        MKT_NODISCARD auto GetDirection() const -> const core::float3 &;

        /** Returns a normalized direction after applying the entity's world transform.
         * @param world Entity-to-world transform, including its parents; translation is ignored.
         * @return Unit world direction, or world down if the transformed direction is invalid.
         */
        MKT_NODISCARD auto GetWorldDirection( const core::float4x4 &world ) const -> core::float3;

        MKT_NODISCARD auto GetInnerConeAngle() const -> float;
        MKT_NODISCARD auto GetOuterConeAngle() const -> float;

        MKT_NODISCARD auto GetCutOff() const -> float;
        MKT_NODISCARD auto GetOuterCutOff() const -> float;

        MKT_NODISCARD auto GetRadius() const -> float;

        MKT_NODISCARD static auto GetMaxConeAngle() -> float;

    private:
        // [Internal usage]
        auto UpdateCutoffs() -> void;

        auto SetNormalizedDirection( core::float3 direction ) -> void;

    private:
        core::float3 mDirection{ 0.0f, -1.0f, 0.0f };// Pointing downwards by default

        // Preserve the previous default: outer 30 degrees with a one-degree fade.
        core::f32 mInnerConeAngle{ 29.0f };
        core::f32 mOuterConeAngle{ 30.0f };

        core::f32 mCutOff{ 0.0f };
        core::f32 mOuterCutOff{ 0.0f };

        core::f32 mRadius{ 10.0f };
    };

    /** What an area light looks like. */
    enum class AreaLightShape : core::u8 {
        eRectangle,
        eMesh,
        eSphere,
        eTube
    };

    // Analytic shapes support raster lighting. Rectangles and mesh hierarchies also
    // support path tracing; mesh emitters retain their authored emissive textures.
    /** Intensity: luminance of the emitting surface in nits ( cd/m² ). */
    class AreaLight : public LightObject {
    public:
        explicit AreaLight()
            : LightObject{ kDefaultAreaLuminance } {
        }

        auto SetRadius( float radius ) -> void;
        auto SetRange( float range ) -> void;
        auto SetTwoSided( bool twoSided ) -> void;
        auto SetSize( const core::float2 &size ) -> void;
        auto SetShape( AreaLightShape shape ) -> void;
        /** Enables material/video texturing for rectangular raster emission. */
        auto SetMaterialEmissionEnabled( bool enabled ) -> void;
        /** Selects an entity's emission material. Zero uses the light entity itself. */
        auto SetEmissionSourceEntityID( core::u64 entityID ) -> void;

        MKT_NODISCARD auto GetRange() const -> float;
        MKT_NODISCARD auto GetRadius() const -> float;
        MKT_NODISCARD auto IsTwoSided() const -> bool;
        MKT_NODISCARD auto GetShape() const -> AreaLightShape;
        MKT_NODISCARD auto GetSize() const -> const core::float2 &;
        MKT_NODISCARD auto IsMaterialEmissionEnabled() const -> bool;
        MKT_NODISCARD auto GetEmissionSourceEntityID() const -> core::u64;

        ~AreaLight() = default;

    private:
        core::float2 mSize{ 1.0f, 1.0f };
        float mRadius{ 0.5f };
        float mRange{ 10.0f };// Raster influence distance from the emitting shape, in metres.

        bool mIsTwoSided{ false };
        bool mMaterialEmissionEnabled{ true };
        core::u64 mEmissionSourceEntityID{};
        AreaLightShape mShape{ AreaLightShape::eRectangle };
    };

    /** A light's intensity as the shaders take it ( LightInfo.mIntensity, LightUnits.hh ), × kPhotometricScale. */
    MKT_NODISCARD auto GetShaderIntensity( const DirectionalLight &light ) -> core::f32;// illuminance
    MKT_NODISCARD auto GetShaderIntensity( const PointLight &light ) -> core::f32;      // luminous intensity Φ / 4π
    MKT_NODISCARD auto GetShaderIntensity( const SpotLight &light ) -> core::f32;       // luminous intensity Φ / Ω_cone
    MKT_NODISCARD auto GetShaderIntensity( const AreaLight &light ) -> core::f32;       // luminance

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_LIGHT_HH
