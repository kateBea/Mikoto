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

#include <cmath>

#include <glm/common.hpp>
#include <glm/exponential.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <Graphics/Modules/Atmosphere/AtmosphereParameters.hh>

#include <Scene/World.hh>

namespace mikoto::graphics {
    // Match AtmosGroundOffset and AtmosSampleMedium in Atmosphere_Common.slang, in kilometers.
    static constexpr core::f32 kGroundOffset{ 0.01f };
    static constexpr core::f32 kOzonePeakAltitude{ 25.0f };
    static constexpr core::f32 kOzoneHalfThickness{ 15.0f };
    static constexpr core::u32 kTransmittanceSteps{ 64 };

    auto FindAtmosphereSun( const scene::World &world, const AtmosphereSettings &settings ) -> AtmosphereSun {
        const core::f32 azimuth{ glm::radians( settings.mSunAzimuth ) };
        const core::f32 elevation{ glm::radians( settings.mSunElevation ) };
        AtmosphereSun sun{
            .mDirection = {
                glm::cos( elevation ) * glm::cos( azimuth ),
                glm::sin( elevation ),
                glm::cos( elevation ) * glm::sin( azimuth ),
            },
        };
        core::float3 lux{ settings.mSunIlluminance };

        if ( settings.mUseDirectionalLight ) {
            if ( const auto found{ world.FindSunLight() } ) {
                sun.mLight = found->mGuid;
                sun.mDirection = found->mDirection;
                lux = found->mIlluminance;
            }
        }

        sun.mIlluminance = glm::clamp( lux, core::float3{ 0.0f }, core::float3{ kMaxSunIlluminance } ) * kPhotometricScale;
        return sun;
    }

    auto MakeAtmosphereData( const AtmosphereSettings &settings, const AtmosphereSun &sun ) -> AtmosphereData {
        return AtmosphereData{
            .mRadii = {
                settings.mPlanetRadius,
                settings.mPlanetRadius + settings.mAtmosphereHeight,
                1.0f / settings.mWorldUnitsPerKilometer,
                settings.mGroundHeight,
            },
            .mRayleigh = core::float4{ core::float3{ 0.005802f, 0.013558f, 0.0331f } * settings.mRayleighScale, 8.0f },
            .mMie = { 0.003996f * settings.mMieScale, 0.00444f * settings.mMieScale, 1.2f, settings.mMieAnisotropy },
            .mOzone = core::float4{ core::float3{ 0.00065f, 0.001881f, 0.000085f } * settings.mOzoneScale, 0.0f },
            .mGround = core::float4{ core::float3{ settings.mGroundAlbedo }, settings.mAerialDistance },
            .mSunDirection = core::float4{ sun.mDirection, glm::radians( settings.mSunAngularRadius ) },
            .mSunIlluminance = core::float4{ sun.mIlluminance, 1.0f },
        };
    }

    auto IsSameAtmosphereMedium( const AtmosphereSettings &first, const AtmosphereSettings &second ) -> bool {
        return first.mPlanetRadius == second.mPlanetRadius && first.mAtmosphereHeight == second.mAtmosphereHeight &&
               first.mRayleighScale == second.mRayleighScale && first.mMieScale == second.mMieScale &&
               first.mOzoneScale == second.mOzoneScale && first.mMieAnisotropy == second.mMieAnisotropy &&
               first.mGroundAlbedo == second.mGroundAlbedo;
    }

    auto GetGroundSunTransmittance( const AtmosphereData &data ) -> core::float3 {
        const core::f32 ground{ data.mRadii.x };
        const core::f32 top{ data.mRadii.y };
        const core::float3 sun{ data.mSunDirection };
        const core::float3 origin{ 0.0f, ground + kGroundOffset, 0.0f };

        // The ray's closest approach to the planet's center; a sun below it is behind the ground.
        const core::f32 projected{ glm::dot( origin, sun ) };
        const core::float3 closest{ origin - projected * sun };
        const core::f32 closestSquared{ glm::dot( closest, closest ) };

        if ( projected < 0.0f && closestSquared <= ground * ground ) {
            return core::float3{ 0.0f };
        }

        const core::f32 distance{ -projected + std::sqrt( glm::max( top * top - closestSquared, 0.0f ) ) };
        const core::f32 step{ distance / core::as<core::f32>( kTransmittanceSteps ) };
        core::float3 opticalDepth{};

        for ( core::u32 i{}; i < kTransmittanceSteps; ++i ) {
            const core::float3 position{ origin + sun * ( step * ( core::as<core::f32>( i ) + 0.5f ) ) };
            const core::f32 altitude{ glm::max( glm::length( position ) - ground, 0.0f ) };
            const core::float3 rayleigh{ core::float3{ data.mRayleigh } * std::exp( -altitude / data.mRayleigh.w ) };
            const core::f32 mie{ data.mMie.y * std::exp( -altitude / data.mMie.z ) };
            const core::f32 ozone{ glm::clamp( 1.0f - glm::abs( altitude - kOzonePeakAltitude ) / kOzoneHalfThickness, 0.0f, 1.0f ) };
            opticalDepth += ( rayleigh + core::float3{ mie } + core::float3{ data.mOzone } * ozone ) * step;
        }

        return glm::exp( -opticalDepth );
    }
}// namespace mikoto::graphics
