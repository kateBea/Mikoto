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


#ifndef MIKOTO_SCENE_WEATHER_HH
#define MIKOTO_SCENE_WEATHER_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    inline constexpr core::f32 kClearVisibility{ 20'000.0f }; /**< metres; from here on there is no fog */
    inline constexpr core::usize kMaxWeatherZones{ 8 };        /**< the one of the whole world included */

    /** What the sky does. */
    struct WeatherState {
        core::f32 mPrecipitation{};     /**< millimetres of water per hour: 2 is light rain, 50 a downpour */
        core::f32 mTemperature{ 15.0f }; /**< degrees Celsius; below 0 it snows, in between comes sleet */
        core::f32 mVisibility{ kClearVisibility }; /**< metres, without what rain and snow take */
        core::f32 mLightningPerMinute{};
        core::f32 mCloudCoverage{ -1.0f }; /**< 0 to 1; below 0 clouds stay as they are */
        core::float3 mFogColor{ 1.0f };    /**< of what takes the visibility: dust and sand aren't white */

        /** The share that falls as snow. */
        MKT_NODISCARD auto GetSnowShare() const -> core::f32;

        MKT_NODISCARD auto operator==( const WeatherState & ) const -> bool = default;
    };

    /** What the weather has done to the ground. */
    struct WeatherGround {
        core::f32 mWetness{};   /**< 0 to 1 */
        core::f32 mPuddles{};   /**< 0 to 1: how full the hollows are */
        core::f32 mSnowDepth{}; /**< metres */

        MKT_NODISCARD auto operator==( const WeatherGround & ) const -> bool = default;
    };

    MKT_NODISCARD auto Mix( const WeatherState &a, const WeatherState &b, core::f32 share ) -> WeatherState;
    MKT_NODISCARD auto Mix( const WeatherGround &a, const WeatherGround &b, core::f32 share ) -> WeatherGround;

    /** Weather everybody knows by name. */
    enum class WeatherPreset : core::u8 {
        eClear,
        eDrizzle,
        eRain,
        eDownpour,
        eThunderstorm,
        eSleet,
        eSnow,
        eBlizzard,
        eMist,
        eSandstorm,
        eCount
    };

    MKT_NODISCARD auto GetWeatherPreset( WeatherPreset preset ) -> WeatherState;

    /** Where one weather reigns: the whole world, or a box in it. */
    struct WeatherZone {
        bool mIsEverywhere{};
        core::float4x4 mWorldToBox{ 1.0f }; /**< metres along the box's axes, from its middle */
        core::float3 mHalfSize{};
        core::f32 mBlendDistance{}; /**< metres inside its sides over which it takes over */
        WeatherState mState{};
        WeatherGround mGround{};

        /** 0 outside, 1 well inside. */
        MKT_NODISCARD auto GetShare( const core::float3 &position ) const -> core::f32;

        MKT_NODISCARD auto operator==( const WeatherZone & ) const -> bool = default;
    };

    /** A flash of lightning. */
    struct LightningStrike {
        core::float3 mPosition{};
        core::f64 mTime{ -1.0 }; /**< WorldTime::mPreviewTime; below 0 there was none yet */
    };

    /** The weather of a world, evaluated by its system and read by everyone else. */
    class Weather final {
    public:
        /** Later zones lie over earlier ones. */
        auto SetZones( eastl::vector<WeatherZone> zones ) -> void;
        auto SetFallVelocity( const core::float3 &velocity ) -> void;
        auto SetStrike( const LightningStrike &strike ) -> void;

        MKT_NODISCARD auto GetZones() const -> const eastl::vector<WeatherZone> & { return mZones; }
        MKT_NODISCARD auto GetStateAt( const core::float3 &position ) const -> WeatherState;
        MKT_NODISCARD auto GetGroundAt( const core::float3 &position ) const -> WeatherGround;

        /** How drops fall, in metres per second: the wind takes them along. */
        MKT_NODISCARD auto GetFallVelocity() const -> const core::float3 & { return mFallVelocity; }
        MKT_NODISCARD auto GetStrike() const -> const LightningStrike & { return mStrike; }

        /** Whether anything about it has to be drawn. */
        MKT_NODISCARD auto IsVisible() const -> bool;

    private:
        eastl::vector<WeatherZone> mZones{};
        core::float3 mFallVelocity{ 0.0f, -9.0f, 0.0f };
        LightningStrike mStrike{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_WEATHER_HH
