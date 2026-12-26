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


#include <glm/glm.hpp>

#include <Scene/Actor.hh>
#include <Scene/Components/WeatherComponent.hh>
#include <Scene/Systems/WeatherSystem.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    static constexpr core::f32 kSpeedOfSound{ 343.0f };// metres per second, in air of 20 degrees

    static_assert( static_cast<core::u32>( scene::WeatherPreset::eCount ) == 10, "WeatherPreset in ScriptApi.yaml follows scene::WeatherPreset" );

    static auto FindWeather() -> scene::WeatherComponent * {
        for ( auto [entity, tag, weather]: ScriptContext::RequireCurrent().GetRegistry().view<scene::TagComponent, scene::WeatherComponent>().each() ) {
            if ( tag.IsActive() && weather.mIsEverywhere ) {
                return &weather;
            }
        }

        return nullptr;
    }

    // A world without weather gets clear one, which the caller then changes.
    static auto RequireWeather() -> scene::WeatherComponent & {
        if ( auto *weather{ FindWeather() } ) {
            return *weather;
        }

        auto &weather{ ScriptContext::RequireCurrent().CreateActor( "Weather" )->AddComponent<scene::WeatherComponent>() };
        weather.mState = scene::GetWeatherPreset( scene::WeatherPreset::eClear );
        weather.mGround = {};
        return weather;
    }

    static auto GetState() -> scene::WeatherState {
        const auto *weather{ FindWeather() };
        return weather ? weather->mState : scene::WeatherState{};
    }

    static auto GetGround() -> scene::WeatherGround {
        const auto *weather{ FindWeather() };
        return weather ? weather->mLiveGround : scene::WeatherGround{};
    }

    template<typename Change>
    static auto ChangeState( Change &&change ) -> void {
        auto &weather{ RequireWeather() };
        change( weather.mState );
        weather.Sanitize();
    }

    auto Weather::GetPrecipitation() -> core::f32 {
        return GetState().mPrecipitation;
    }

    auto Weather::SetPrecipitation( const core::f32 value ) -> void {
        ChangeState( [value]( scene::WeatherState &state ) { state.mPrecipitation = value; } );
    }

    auto Weather::GetTemperature() -> core::f32 {
        return GetState().mTemperature;
    }

    auto Weather::SetTemperature( const core::f32 value ) -> void {
        ChangeState( [value]( scene::WeatherState &state ) { state.mTemperature = value; } );
    }

    auto Weather::GetVisibility() -> core::f32 {
        return GetState().mVisibility;
    }

    auto Weather::SetVisibility( const core::f32 value ) -> void {
        ChangeState( [value]( scene::WeatherState &state ) { state.mVisibility = value; } );
    }

    auto Weather::GetWetness() -> core::f32 {
        return GetGround().mWetness;
    }

    auto Weather::SetWetness( const core::f32 value ) -> void {
        RequireWeather().mLiveGround.mWetness = glm::clamp( value, 0.0f, 1.0f );
    }

    auto Weather::GetPuddles() -> core::f32 {
        return GetGround().mPuddles;
    }

    auto Weather::SetPuddles( const core::f32 value ) -> void {
        RequireWeather().mLiveGround.mPuddles = glm::clamp( value, 0.0f, 1.0f );
    }

    auto Weather::GetSnowDepth() -> core::f32 {
        return GetGround().mSnowDepth;
    }

    auto Weather::SetSnowDepth( const core::f32 value ) -> void {
        RequireWeather().mLiveGround.mSnowDepth = glm::max( value, 0.0f );
    }

    auto Weather::TransitionTo( const WeatherPreset preset, const core::f32 seconds ) -> void {
        RequireWeather().TransitionTo( scene::GetWeatherPreset( static_cast<scene::WeatherPreset>( preset ) ), seconds );
    }

    auto Weather::GetPrecipitationAt( const core::float3 &position ) -> core::f32 {
        return ScriptContext::RequireCurrent().GetWeather().GetStateAt( position ).mPrecipitation;
    }

    auto Weather::GetWetnessAt( const core::float3 &position ) -> core::f32 {
        return ScriptContext::RequireCurrent().GetWeather().GetGroundAt( position ).mWetness;
    }

    auto Weather::GetSnowDepthAt( const core::float3 &position ) -> core::f32 {
        return ScriptContext::RequireCurrent().GetWeather().GetGroundAt( position ).mSnowDepth;
    }

    auto Weather::IsSheltered( const core::float3 &position ) -> bool {
        return scene::IsSheltered( ScriptContext::RequireCurrent(), position );
    }

    auto Weather::GetSecondsToThunder( const core::float3 &position ) -> core::f32 {
        const auto &world{ ScriptContext::RequireCurrent() };
        const auto &strike{ world.GetWeather().GetStrike() };

        if ( strike.mTime < 0.0 ) {
            return -1.0f;
        }

        const auto since{ static_cast<core::f32>( world.GetTime().mPreviewTime - strike.mTime ) };
        return glm::max( glm::distance( strike.mPosition, position ) / kSpeedOfSound - since, -1.0f );
    }
}// namespace mikoto::scripting::api
