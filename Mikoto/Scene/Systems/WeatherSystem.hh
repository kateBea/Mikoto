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


#ifndef MIKOTO_SCENE_SYSTEMS_WEATHER_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_WEATHER_SYSTEM_HH

#include <random>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    /**
     * Turns the world's weather components into its Weather: changes from one to the next, water that gathers and
     * dries, snow that piles up and melts, and lightning.
     */
    class WeatherSystem final : public WorldSystem {
    public:
        auto OnStateChanged( World &world, WorldState previous, WorldState next ) -> void override;
        auto Update( WorldFrame &frame ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

    private:
        auto UpdateLightning( WorldFrame &frame, core::f32 perMinute ) -> void;

    private:
        std::minstd_rand mRandom{};
        core::f32 mSecondsToStrike{ -1.0f };
        core::u64 mFlash{}; /**< the actor whose lamp is the flash */
    };

    /** Whether something that doesn't move keeps rain and snow away from a place. It asks physics, so only in play. */
    MKT_NODISCARD auto IsSheltered( const World &world, const core::float3 &position ) -> bool;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_WEATHER_SYSTEM_HH
