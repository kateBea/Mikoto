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

#ifndef MIKOTO_RENDERER_CORE_LIGHT_HH
#define MIKOTO_RENDERER_CORE_LIGHT_HH

#include <cmath>

#include <EASTL/shared_ptr.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Core/IesProfile.hh>
#include <Renderer/Core/LightUnits.hh>

namespace mikoto::renderer {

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
        MKT_NODISCARD auto GetIesProfile() const -> const IesProfile *;
        /** The profile's texture for raster lighting, created on first use; empty without a profile or a GPU. */
        MKT_NODISCARD auto GetIesTexture() const -> rhi::TextureHandle;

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
        mutable rhi::TextureHandle mIesTexture{};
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
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_LIGHT_HH
