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


#ifndef MIKOTO_SCENE_COMPONENTS_WEATHER_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_WEATHER_COMPONENT_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/Weather.hh>

namespace mikoto::scene {

    /** The weather of the whole world or of a box in it: rain, snow, fog and lightning, and the wet or white ground they leave. */
    struct WeatherComponent {
        bool mIsEverywhere{ true };
        core::float3 mSize{ 100.0f, 60.0f, 100.0f }; /**< of the box, in the actor's local space */
        core::f32 mBlendDistance{ 20.0f };           /**< metres inside its sides over which its weather takes over */
        core::i32 mPriority{};                       /**< where boxes overlap, the highest one wins */

        WeatherState mState{ GetWeatherPreset( WeatherPreset::eRain ) };
        /** How the ground is when the game starts. In the editor it stays like this. */
        WeatherGround mGround{ .mWetness = 1.0f, .mPuddles = 0.5f };

        bool mChangesGround{ true };        /**< in play, rain fills puddles and sun dries them */
        core::f32 mGroundSpeed{ 60.0f };    /**< how much faster than in nature: 60 turns an hour into a minute */
        core::f32 mDryingMinutes{ 60.0f };  /**< for a wet street to dry, in nature */

        /** Changes to another weather over some seconds. */
        auto TransitionTo( const WeatherState &state, core::f32 seconds ) -> void;

        auto Sanitize() -> void;

        /** Settings only. */
        MKT_NODISCARD auto HasSameSettings( const WeatherComponent &other ) const -> bool;

        // Runtime only ( WeatherSystem ).
        struct Transition {
            WeatherState mFrom{};
            core::f32 mSeconds{};
            core::f32 mPassed{};
        } mTransition{};
        WeatherGround mLiveGround{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_WEATHER_COMPONENT_HH
