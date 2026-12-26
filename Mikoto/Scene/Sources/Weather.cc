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

#include <EASTL/algorithm.h>

#include <Scene/Weather.hh>

namespace mikoto::scene {

    using namespace core;

    // Between these temperatures snow turns into rain.
    static constexpr f32 kAllSnow{ 0.0f };
    static constexpr f32 kAllRain{ 2.0f };

    // Without a cloud coverage of their own two weathers leave the clouds alone; one with a coverage wins.
    static auto MixCoverage( const f32 a, const f32 b, const f32 share ) -> f32 {
        if ( a < 0.0f || b < 0.0f ) {
            return share < 0.5f ? a : b;
        }

        return glm::mix( a, b, share );
    }

    auto WeatherState::GetSnowShare() const -> f32 {
        return 1.0f - glm::smoothstep( kAllSnow, kAllRain, mTemperature );
    }

    auto Mix( const WeatherState &a, const WeatherState &b, const f32 share ) -> WeatherState {
        return WeatherState{
            .mPrecipitation = glm::mix( a.mPrecipitation, b.mPrecipitation, share ),
            .mTemperature = glm::mix( a.mTemperature, b.mTemperature, share ),
            // Fog adds up by its density, which is one over the visibility.
            .mVisibility = 1.0f / glm::mix( 1.0f / glm::max( a.mVisibility, 1.0f ), 1.0f / glm::max( b.mVisibility, 1.0f ), share ),
            .mLightningPerMinute = glm::mix( a.mLightningPerMinute, b.mLightningPerMinute, share ),
            .mCloudCoverage = MixCoverage( a.mCloudCoverage, b.mCloudCoverage, share ),
            .mFogColor = glm::mix( a.mFogColor, b.mFogColor, share ),
        };
    }

    auto Mix( const WeatherGround &a, const WeatherGround &b, const f32 share ) -> WeatherGround {
        return WeatherGround{
            .mWetness = glm::mix( a.mWetness, b.mWetness, share ),
            .mPuddles = glm::mix( a.mPuddles, b.mPuddles, share ),
            .mSnowDepth = glm::mix( a.mSnowDepth, b.mSnowDepth, share ),
        };
    }

    auto GetWeatherPreset( const WeatherPreset preset ) -> WeatherState {
        switch ( preset ) {
            case WeatherPreset::eDrizzle:
                return { .mPrecipitation = 0.7f, .mTemperature = 12.0f, .mVisibility = 6'000.0f, .mCloudCoverage = 0.75f };
            case WeatherPreset::eRain:
                return { .mPrecipitation = 6.0f, .mTemperature = 12.0f, .mVisibility = 4'000.0f, .mCloudCoverage = 0.9f };
            case WeatherPreset::eDownpour:
                return { .mPrecipitation = 45.0f, .mTemperature = 14.0f, .mVisibility = 1'500.0f, .mCloudCoverage = 1.0f };
            case WeatherPreset::eThunderstorm:
                return { .mPrecipitation = 60.0f, .mTemperature = 17.0f, .mVisibility = 1'500.0f, .mLightningPerMinute = 6.0f, .mCloudCoverage = 1.0f };
            case WeatherPreset::eSleet:
                return { .mPrecipitation = 4.0f, .mTemperature = 1.0f, .mVisibility = 3'000.0f, .mCloudCoverage = 0.9f };
            case WeatherPreset::eSnow:
                return { .mPrecipitation = 2.5f, .mTemperature = -3.0f, .mVisibility = 4'000.0f, .mCloudCoverage = 0.85f };
            case WeatherPreset::eBlizzard:
                return { .mPrecipitation = 10.0f, .mTemperature = -8.0f, .mVisibility = 150.0f, .mCloudCoverage = 1.0f };
            case WeatherPreset::eMist:
                return { .mTemperature = 6.0f, .mVisibility = 120.0f, .mCloudCoverage = 0.5f };
            case WeatherPreset::eSandstorm:
                return { .mTemperature = 34.0f, .mVisibility = 60.0f, .mCloudCoverage = 0.1f, .mFogColor = { 0.78f, 0.55f, 0.33f } };
            default:
                return { .mTemperature = 20.0f, .mCloudCoverage = 0.25f };
        }
    }

    auto WeatherZone::GetShare( const float3 &position ) const -> f32 {
        if ( mIsEverywhere ) {
            return 1.0f;
        }

        const float3 local{ mWorldToBox * float4{ position, 1.0f } };
        const auto inside{ mHalfSize - glm::abs( local ) };
        const auto nearest{ glm::min( inside.x, glm::min( inside.y, inside.z ) ) };
        return mBlendDistance > 0.0f ? glm::clamp( nearest / mBlendDistance, 0.0f, 1.0f ) : ( nearest >= 0.0f ? 1.0f : 0.0f );
    }

    auto Weather::SetZones( eastl::vector<WeatherZone> zones ) -> void {
        mZones = eastl::move( zones );
        mZones.resize( eastl::min( mZones.size(), kMaxWeatherZones ) );
    }

    auto Weather::SetFallVelocity( const float3 &velocity ) -> void {
        mFallVelocity = velocity;
    }

    auto Weather::SetStrike( const LightningStrike &strike ) -> void {
        mStrike = strike;
    }

    auto Weather::GetStateAt( const float3 &position ) const -> WeatherState {
        WeatherState state{};

        for ( const auto &zone: mZones ) {
            state = Mix( state, zone.mState, zone.GetShare( position ) );
        }

        return state;
    }

    auto Weather::GetGroundAt( const float3 &position ) const -> WeatherGround {
        WeatherGround ground{};

        for ( const auto &zone: mZones ) {
            ground = Mix( ground, zone.mGround, zone.GetShare( position ) );
        }

        return ground;
    }

    auto Weather::IsVisible() const -> bool {
        return eastl::any_of( mZones.begin(), mZones.end(), []( const WeatherZone &zone ) {
            const auto &ground{ zone.mGround };
            return zone.mState.mPrecipitation > 0.0f || ground.mWetness > 0.0f || ground.mPuddles > 0.0f || ground.mSnowDepth > 0.0f;
        } );
    }
}// namespace mikoto::scene
