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

#ifndef MIKOTO_SCENE_COMPONENTS_SEA_STATE_HH
#define MIKOTO_SCENE_COMPONENTS_SEA_STATE_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Scene/Components/EnvironmentComponents.hh>

namespace mikoto::scene {

    /**
     * What the sea is like: the wind over it, the swell from far away, how sharp the crests are and
     * how much foam they leave. Built in for four kinds of weather, and kept as assets
     * ( .mktsea, YAML ). It says nothing about where the wind comes from: that stays with the water.
     */
    struct SeaState {
        static constexpr const char *kExtension{ ".mktsea" };

        eastl::string mName{};

        core::f32 mWindSpeed{ 9.0f };    /**< Metres per second. */
        core::f32 mFetch{ 100000.0f };   /**< Metres the wind travelled over water. */
        core::f32 mAmplitude{ 1.0f };    /**< Multiplies the height of every wave. */
        core::f32 mChoppiness{ 1.0f };

        // Swell.
        core::f32 mSwellHeight{ .8f };   /**< Metres, crest to trough. */
        core::f32 mSwellPeriod{ 9.0f };  /**< Seconds. */
        core::f32 mSwellDirection{ 30.0f }; /**< Degrees from the wind. */
        core::f32 mSwellElongation{ .4f };

        // Foam.
        core::f32 mFoamThreshold{ .81f };
        core::f32 mFoamGrowth{ 8.0f };
        core::f32 mFoamDecay{ .35f };

        core::f32 mSpray{ .3f };

        /** @p settings with this state's weather; what a state doesn't hold stays. */
        MKT_NODISCARD auto Apply( const WaterSimulationComponent::FftSettings &settings ) const -> WaterSimulationComponent::FftSettings;

        /** Calm, breeze, rough and storm. */
        MKT_NODISCARD static auto GetPresets() -> eastl::span<const SeaState>;

        /** Reads the settings of a water back into a state, to save them. */
        MKT_NODISCARD static auto From( const WaterSimulationComponent::FftSettings &settings ) -> SeaState;

        /** The state in a file, or nothing when it cannot be read. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> eastl::optional<SeaState>;
        /** Writes the state to a file; false on failure. */
        MKT_NODISCARD static auto Save( const filesystem::Path &path, const SeaState &state ) -> bool;
    };

    /** What a new water starts with, whoever adds it: a breeze and the settings older scenes don't have. */
    auto SetNewWaterDefaults( WaterSimulationComponent &water ) -> void;
    auto SetNewWaterDefaults( WaterRenderComponent &water ) -> void;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_SEA_STATE_HH
