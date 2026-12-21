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

#include <Logging/Logger.hh>

#include <Renderer/Core/Light.hh>
#include <Renderer/Core/RenderSystem.hh>

namespace mikoto::renderer {
    auto LightObject::SetIesProfile( const filesystem::Path &path ) -> void {
        if ( path == mIesPath ) {
            return;
        }

        mIesPath = path;
        mIesProfile.reset();
        mIesTexture = rhi::TextureHandle{};

        if ( !path.IsEmpty() ) {
            try {
                mIesProfile = eastl::make_shared<const IesProfile>( LoadIesProfile( path ) );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "IES profile {}: {}", path.GetC_Str(), error.what() );
            }
        }

        BumpRevision();
    }

    auto LightObject::GetIesProfilePath() const -> const filesystem::Path & {
        return mIesPath;
    }

    auto LightObject::GetIesProfile() const -> const IesProfile * {
        return mIesProfile.get();
    }

    auto LightObject::GetIesTexture() const -> rhi::TextureHandle {
        if ( !mIesTexture && mIesProfile ) {
            if ( auto *rendering{ RenderSystem::GetPtr() }; rendering && rendering->GetGpuDevice() ) {
                mIesTexture = CreateIesProfileTexture( *rendering->GetGpuDevice(), *mIesProfile );
            }
        }
        return mIesTexture;
    }

    auto LightObject::SetColor( const core::float3 &color ) -> void {
        MKT_BEGIN_PROFILER();
        const auto previousColor{ mColor };

        mColor = color;

        if ( mColor != previousColor ) {
            BumpRevision();
        }
    }


    auto LightObject::GetColor() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mColor;
    }


    auto LightObject::SetIntensity( float intensity ) -> void {
        MKT_BEGIN_PROFILER();
        const auto previousIntensity{ mIntensity };

        mIntensity = glm::max( intensity, 0.0f );
        if ( mIntensity != previousIntensity ) {
            BumpRevision();
        }
    }


    auto LightObject::GetIntensity() const -> float {
        MKT_BEGIN_PROFILER();
        return mIntensity;
    }


    auto LightObject::SetIsShadowCaster( bool value ) -> void {
        MKT_BEGIN_PROFILER();
        const auto previousIsShadowCaster{ mIsShadowCaster };

        mIsShadowCaster = value;
        if ( mIsShadowCaster != previousIsShadowCaster ) {
            BumpRevision();
        }
    }


    auto LightObject::IsShadowCaster() const -> bool {
        MKT_BEGIN_PROFILER();
        return mIsShadowCaster;
    }


    auto PointLight::SetRadius( float radius ) -> void {
        MKT_BEGIN_PROFILER();
        const auto previousRadius{ mRadius };

        mRadius = glm::max( radius, .02f );
        if ( mRadius != previousRadius ) {
            BumpRevision();
        }
    }


    auto PointLight::GetRadius() const -> float {
        MKT_BEGIN_PROFILER();
        return mRadius;
    }

    auto PointLight::SetSourceRadius( float radius ) -> void {
        const auto previousSourceRadius{ mSourceRadius };

        mSourceRadius = glm::max( radius, 0.0f );
        if ( mSourceRadius != previousSourceRadius ) {
            BumpRevision();
        }
    }

    auto PointLight::GetSourceRadius() const -> float {
        return mSourceRadius;
    }

    auto DirectionalLight::SetAngularRadius( float degrees ) -> void {
        const auto previousAngularRadius{ mAngularRadius };

        mAngularRadius = glm::clamp( degrees, 0.0f, 10.0f );
        if ( mAngularRadius != previousAngularRadius ) {
            BumpRevision();
        }
    }

    auto DirectionalLight::GetAngularRadius() const -> float {
        return mAngularRadius;
    }


    auto DirectionalLight::GetDirection() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mDirection;
    }


    auto GetIntensityUnit( const LightType type ) -> core::cstr {
        switch ( type ) {
            case LightType::eDirectional: return "lx";
            case LightType::ePoint:
            case LightType::eSpot: return "lm";
            case LightType::eAreaLight: return "nit";
            case LightType::eSkyLight: break;
        }

        return "";
    }

    auto GetShaderIntensity( const DirectionalLight &light ) -> core::f32 {
        return IlluminanceToShader( light.GetIntensity() );
    }

    auto GetShaderIntensity( const PointLight &light ) -> core::f32 {
        return LuminousPowerToShaderIntensity( light.GetIntensity() );
    }

    auto GetShaderIntensity( const SpotLight &light ) -> core::f32 {
        return SpotLuminousPowerToShaderIntensity( light.GetIntensity(), light.GetOuterCutOff() );
    }

    auto GetShaderIntensity( const AreaLight &light ) -> core::f32 {
        return LuminanceToShader( light.GetIntensity() );
    }

    SpotLight::SpotLight()
        : LightObject{ kDefaultLuminousPower } {
        MKT_BEGIN_PROFILER();
        UpdateCutoffs();
    }


    auto SpotLight::SetConeAngles( float innerDegrees, float outerDegrees ) -> void {
        const auto previousOuterConeAngle{ mOuterConeAngle };
        const auto previousInnerConeAngle{ mInnerConeAngle };

        // Apply pairs together so imported inner angles are not clamped against
        // the previous outer angle. Equal angles retain a hard-edged cone.
        mOuterConeAngle = glm::clamp( outerDegrees, 0.0f, GetMaxConeAngle() );
        mInnerConeAngle = glm::clamp( innerDegrees, 0.0f, mOuterConeAngle );
        UpdateCutoffs();
        if ( mOuterConeAngle != previousOuterConeAngle || mInnerConeAngle != previousInnerConeAngle ) {
            BumpRevision();
        }
    }

    auto SpotLight::SetInnerConeAngle( float degrees ) -> void {
        SetConeAngles( degrees, mOuterConeAngle );
    }

    auto SpotLight::SetOuterConeAngle( float degrees ) -> void {
        SetConeAngles( mInnerConeAngle, degrees );
    }

    auto SpotLight::SetRadius( float radius ) -> void {
        MKT_BEGIN_PROFILER();
        const auto previousRadius{ mRadius };

        mRadius = glm::max( radius, .02f );
        if ( mRadius != previousRadius ) {
            BumpRevision();
        }
    }


    auto SpotLight::GetMaxConeAngle() -> float {
        return 90.0f;
    }

    auto SpotLight::GetDirection() const -> const core::float3 & {
        MKT_BEGIN_PROFILER();
        return mDirection;
    }


    auto SpotLight::GetInnerConeAngle() const -> float {
        return mInnerConeAngle;
    }

    auto SpotLight::GetOuterConeAngle() const -> float {
        return mOuterConeAngle;
    }


    auto SpotLight::GetCutOff() const -> float {
        MKT_BEGIN_PROFILER();
        return mCutOff;
    }


    auto SpotLight::GetOuterCutOff() const -> float {
        MKT_BEGIN_PROFILER();
        return mOuterCutOff;
    }


    auto SpotLight::GetRadius() const -> float {
        MKT_BEGIN_PROFILER();
        return mRadius;
    }


    auto SpotLight::UpdateCutoffs() -> void {
        MKT_BEGIN_PROFILER();
        // Upload cosine thresholds once; shading interpolates in cosine space.
        // Clamp the 90-degree endpoint against floating-point cosine roundoff.
        mCutOff = glm::max( 0.0f, glm::cos( glm::radians( mInnerConeAngle ) ) );
        mOuterCutOff = glm::max( 0.0f, glm::cos( glm::radians( mOuterConeAngle ) ) );
    }

    auto DirectionalLight::SetNormalizedDirection( core::float3 direction ) -> void {
        MKT_BEGIN_PROFILER();
        const auto previousDirection{ mDirection };

        mDirection = NormalizeDirection( direction );
        if ( mDirection != previousDirection ) {
            BumpRevision();
        }
    }

    auto SpotLight::SetNormalizedDirection( core::float3 direction ) -> void {
        MKT_BEGIN_PROFILER();
        const auto previousDirection{ mDirection };

        mDirection = NormalizeDirection( direction );
        if ( mDirection != previousDirection ) {
            BumpRevision();
        }
    }

    auto LightObject::NormalizeDirection( core::float3 direction ) -> core::float3 {
        const core::f32 length2{ glm::dot( direction, direction ) };
        return length2 > 1e-12f ? direction / glm::sqrt( length2 ) : core::float3{ 0, -1, 0 };
    }

    auto DirectionalLight::GetWorldDirection( const core::float4x4 &world ) const -> core::float3 {
        return NormalizeDirection( core::float3{ world * core::float4{ mDirection, 0.0f } } );
    }

    auto SpotLight::GetWorldDirection( const core::float4x4 &world ) const -> core::float3 {
        return NormalizeDirection( core::float3{ world * core::float4{ mDirection, 0.0f } } );
    }

    auto AreaLight::SetSize( const core::float2 &size ) -> void {
        const auto previousSize{ mSize };

        for ( int axis{}; axis < 2; ++axis ) {
            mSize[axis] = glm::max( size[axis], 0.0f );
        }
        if ( mSize != previousSize ) {
            BumpRevision();
        }
    }

    auto AreaLight::GetSize() const -> const core::float2 & {
        return mSize;
    }

    auto AreaLight::SetRadius( float radius ) -> void {
        const auto previousRadius{ mRadius };

        mRadius = glm::max( radius, 0.0f );
        if ( mRadius != previousRadius ) {
            BumpRevision();
        }
    }

    auto AreaLight::GetRadius() const -> float {
        return mRadius;
    }

    auto AreaLight::SetRange( float range ) -> void {
        const auto previousRange{ mRange };

        mRange = glm::max( range, 0.0f );
        if ( mRange != previousRange ) {
            BumpRevision();
        }
    }

    auto AreaLight::GetRange() const -> float {
        return mRange;
    }

    auto AreaLight::SetTwoSided( bool twoSided ) -> void {
        const auto previousIsTwoSided{ mIsTwoSided };

        mIsTwoSided = twoSided;
        if ( mIsTwoSided != previousIsTwoSided ) {
            BumpRevision();
        }
    }

    auto AreaLight::IsTwoSided() const -> bool {
        return mIsTwoSided;
    }

    auto AreaLight::SetShape( AreaLightShape shape ) -> void {
        const auto previousShape{ mShape };

        mShape = shape <= AreaLightShape::eTube ? shape : AreaLightShape::eRectangle;
        if ( mShape != previousShape ) {
            BumpRevision();
        }
    }

    auto AreaLight::SetMaterialEmissionEnabled( bool enabled ) -> void {
        const auto previousMaterialEmissionEnabled{ mMaterialEmissionEnabled };

        mMaterialEmissionEnabled = enabled;
        if ( mMaterialEmissionEnabled != previousMaterialEmissionEnabled ) {
            BumpRevision();
        }
    }

    auto AreaLight::SetEmissionSourceEntityID( core::u64 entityID ) -> void {
        const auto previousEmissionSourceEntityID{ mEmissionSourceEntityID };

        mEmissionSourceEntityID = entityID;
        if ( mEmissionSourceEntityID != previousEmissionSourceEntityID ) {
            BumpRevision();
        }
    }

    auto AreaLight::GetEmissionSourceEntityID() const -> core::u64 {
        return mEmissionSourceEntityID;
    }

    auto AreaLight::IsMaterialEmissionEnabled() const -> bool {
        return mMaterialEmissionEnabled;
    }

    auto AreaLight::GetShape() const -> AreaLightShape {
        return mShape;
    }
}// namespace mikoto::renderer
