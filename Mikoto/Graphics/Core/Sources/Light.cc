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

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <numbers>
#include <string>

#include <ankerl/unordered_dense.h>

#include <glm/glm.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/string.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Graphics/Core/Light.hh>

#include <Logging/Logger.hh>

namespace mikoto::graphics {

    using namespace core;

    // =================================================
    // IES profiles
    // =================================================

    static constexpr f32 kPi{ std::numbers::pi_v<f32> };
    static constexpr f32 kFullTurnDegrees{ 360.0f };
    static constexpr f32 kHalfTurnDegrees{ 180.0f };
    static constexpr f32 kQuarterTurnDegrees{ 90.0f };

    // LM-63's photometric types: 1 is type C ( vertical angles from the lamp axis ).
    static constexpr u32 kPhotometricTypeC{ 1 };
    // The ten numbers before the ballast line, and the three on it.
    static constexpr usize kHeaderNumbers{ 13 };

    /** Whitespace- and comma-separated numbers after a position. */
    class IesNumbers {
    public:
        explicit IesNumbers( eastl::string_view text )
            : mText{ text } {
        }

        auto Next() -> f32 {
            while ( mPosition < mText.size() && ( std::isspace( static_cast<unsigned char>( mText[mPosition] ) ) || mText[mPosition] == ',' ) ) {
                ++mPosition;
            }

            const auto start{ mPosition };
            while ( mPosition < mText.size() && !std::isspace( static_cast<unsigned char>( mText[mPosition] ) ) && mText[mPosition] != ',' ) {
                ++mPosition;
            }

            if ( start == mPosition ) {
                MKT_THROW_RUNTIME_ERROR( "The IES file ends early." );
            }

            return std::strtof( eastl::string{ mText.substr( start, mPosition - start ) }.c_str(), nullptr );
        }

    private:
        eastl::string_view mText{};
        usize mPosition{};
    };

    // Linear interpolation in a table of increasing angles: the segment and its fraction, or none
    // outside the table.
    static auto FindSegment( const eastl::vector<f32> &angles, const f32 angle, usize &index, f32 &fraction ) -> bool {
        if ( angles.size() == 1 ) {
            index = 0;
            fraction = 0.0f;
            return angle == angles.front();
        }

        if ( angle < angles.front() || angle > angles.back() ) {
            return false;
        }

        index = 0;
        while ( index + 2 < angles.size() && angle > angles[index + 1] ) {
            ++index;
        }

        const f32 span{ angles[index + 1] - angles[index] };
        fraction = span > 0.0f ? ( angle - angles[index] ) / span : 0.0f;
        return true;
    }

    // The horizontal angle the file covers for φ, by its symmetry: one plane ( 0 ), a quadrant
    // ( 0–90 ), a half ( 0–180 ) or all of it.
    static auto FoldHorizontalAngle( const f32 phi, const f32 last ) -> f32 {
        if ( last <= 0.0f ) {
            return 0.0f;
        }
        if ( last <= kQuarterTurnDegrees ) {
            const f32 half{ std::fmod( phi, kHalfTurnDegrees ) };
            return half > kQuarterTurnDegrees ? kHalfTurnDegrees - half : half;
        }
        if ( last <= kHalfTurnDegrees ) {
            return phi > kHalfTurnDegrees ? kFullTurnDegrees - phi : phi;
        }
        return phi;
    }

    auto ParseIesProfile( const eastl::string_view text ) -> IesProfile {
        const auto tilt{ text.find( "TILT=" ) };
        if ( tilt == eastl::string_view::npos ) {
            MKT_THROW_RUNTIME_ERROR( "Not an IES ( LM-63 ) file: no TILT line." );
        }

        const auto lineEnd{ text.find( '\n', tilt ) };
        if ( lineEnd == eastl::string_view::npos ) {
            MKT_THROW_RUNTIME_ERROR( "The IES file ends after its TILT line." );
        }

        IesNumbers numbers{ text.substr( lineEnd + 1 ) };

        // TILT=INCLUDE carries the lamp's tilt table: its geometry, count, angles and factors.
        if ( text.substr( tilt, lineEnd - tilt ).find( "INCLUDE" ) != eastl::string_view::npos ) {
            ( void )numbers.Next();
            const auto pairs{ static_cast<u32>( numbers.Next() ) };
            for ( u32 value{}; value < 2 * pairs; ++value ) {
                ( void )numbers.Next();
            }
        }

        f32 header[kHeaderNumbers]{};
        for ( auto &value: header ) {
            value = numbers.Next();
        }

        const auto verticalCount{ static_cast<u32>( header[3] ) };
        const auto horizontalCount{ static_cast<u32>( header[4] ) };
        const auto photometricType{ static_cast<u32>( header[5] ) };

        if ( photometricType != kPhotometricTypeC ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "IES photometric type {} is not read; only type C ( 1 ) is.", photometricType ) );
        }
        if ( verticalCount == 0 || horizontalCount == 0 ) {
            MKT_THROW_RUNTIME_ERROR( "The IES file has no angles." );
        }

        eastl::vector<f32> vertical( verticalCount );
        eastl::vector<f32> horizontal( horizontalCount );
        eastl::vector<f32> candela( usize{ verticalCount } * horizontalCount );

        for ( auto &angle: vertical ) {
            angle = numbers.Next();
        }
        for ( auto &angle: horizontal ) {
            angle = numbers.Next();
        }
        for ( auto &value: candela ) {
            value = glm::max( numbers.Next(), 0.0f );
        }

        // Candela table rows are horizontal angles, each with every vertical angle.
        const auto lookUp{ [&]( const f32 theta, const f32 phi ) -> f32 {
            usize v{};
            usize h{};
            f32 tv{};
            f32 th{};

            if ( !FindSegment( vertical, theta, v, tv ) || !FindSegment( horizontal, FoldHorizontalAngle( phi, horizontal.back() ), h, th ) ) {
                return 0.0f;
            }

            const usize v1{ glm::min( v + 1, vertical.size() - 1 ) };
            const usize h1{ glm::min( h + 1, horizontal.size() - 1 ) };
            const auto at{ [&]( usize row, usize column ) { return candela[row * verticalCount + column]; } };
            const f32 first{ at( h, v ) + ( at( h, v1 ) - at( h, v ) ) * tv };
            const f32 second{ at( h1, v ) + ( at( h1, v1 ) - at( h1, v ) ) * tv };
            return first + ( second - first ) * th;
        } };

        // Texel centres over θ ∈ [ 0, 180° ] and φ ∈ [ 0, 360° ).
        IesProfile profile{};
        profile.mValues.resize( kIesSampleCount );
        const f32 thetaStep{ kHalfTurnDegrees / kIesVerticalSamples };
        const f32 phiStep{ kFullTurnDegrees / kIesHorizontalSamples };
        f32 integral{};

        for ( u32 row{}; row < kIesVerticalSamples; ++row ) {
            const f32 theta{ ( static_cast<f32>( row ) + 0.5f ) * thetaStep };
            const f32 sine{ std::sin( glm::radians( theta ) ) };

            for ( u32 column{}; column < kIesHorizontalSamples; ++column ) {
                const f32 value{ lookUp( theta, ( static_cast<f32>( column ) + 0.5f ) * phiStep ) };
                profile.mValues[row * kIesHorizontalSamples + column] = value;
                integral += value * sine * glm::radians( thetaStep ) * glm::radians( phiStep );
            }
        }

        if ( integral <= 0.0f ) {
            MKT_THROW_RUNTIME_ERROR( "The IES profile emits no light." );
        }

        const f32 mean{ integral / kSphereSolidAngle };
        for ( auto &value: profile.mValues ) {
            value /= mean;
        }
        return profile;
    }

    auto LoadIesProfile( const filesystem::Path &path ) -> eastl::shared_ptr<const IesProfile> {
        static std::mutex mutex{};
        static ankerl::unordered_dense::map<eastl::string, eastl::weak_ptr<const IesProfile>> profiles{};

        const std::lock_guard lock{ mutex };
        auto &known{ profiles[path.GetAbsolute()] };

        if ( auto profile{ known.lock() } ) {
            return profile;
        }

        std::ifstream file{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };

        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot open the IES file {}.", path.GetC_Str() ) );
        }

        const std::string text{ std::istreambuf_iterator<char>{ file }, std::istreambuf_iterator<char>{} };
        auto profile{ eastl::make_shared<const IesProfile>( ParseIesProfile( { text.data(), text.size() } ) ) };
        known = profile;

        return profile;
    }

    // =================================================
    // Lights
    // =================================================

    auto LightObject::SetIesProfile( const filesystem::Path &path ) -> void {
        if ( path == mIesPath ) {
            return;
        }

        mIesPath = path;
        mIesProfile.reset();

        if ( !path.IsEmpty() ) {
            try {
                mIesProfile = LoadIesProfile( path );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "IES profile {}: {}", path.GetC_Str(), error.what() );
            }
        }

        BumpRevision();
    }

    auto LightObject::GetIesProfilePath() const -> const filesystem::Path & {
        return mIesPath;
    }

    auto LightObject::GetIesProfile() const -> const eastl::shared_ptr<const IesProfile> & {
        return mIesProfile;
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

}// namespace mikoto::graphics
